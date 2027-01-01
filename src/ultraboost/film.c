// film.c - see film.h
#include "film.h"
#include "pict.h"
#include "prog.h"
#include "filmcodec.h"
#include "film_hot.h"
#include "engine.h"
#include "copro.h"
#include "hal.h"
#include "ub_port.h"
#include "sound.h"
#include "v9990_port.h"
#include <stdio.h>

#define REF0  (FILM_MEM)
#define REF1  (FILM_MEM + 0x20000u)
#define STATE (FILM_MEM + 0x40000u)
#define PCM   (FILM_MEM + 0x50000u)
#define PCM_N 16384u                    // samples of 2 x 16 bits
#define RMASK (FILM_RING_SIZE - 1)
enum { W_IDLE, W_SQUARES, W_READY };        // the next picture: not begun, being decoded, there to be drawn
enum { D_NONE, D_RUN, D_DONE };             // the drawing: free, being made, made and waiting for its time

// All of its state is in card memory, through the cache (hal_card_private): SRAM is short
#if defined(UB_DEVICE) && UB_DEVICE
#define DRAW_CORE1 1
#else
#define DRAW_CORE1 0                         // (one thread)
#endif
typedef struct {
    fc_t f;
    uint32_t wr, rd, au;                // the ring: bytes put, the next picture's packet, the next sound's (all counted from the start)
    uint32_t skip;                      // bytes to pass over (the list of key pictures)
    uint32_t pics, pic, apic;           // how many there are, the next to decode, the next whose sound to unpack
    uint32_t shown;                     // the last one shown
    uint32_t f100, rate, need;          // pictures in 100 s; sound samples a second; bytes to have before it goes
    uint32_t data_rate, shape;
    uint64_t t, due;                    // the film's time and the picture's (us)
    uint32_t us0;                       // the clock when t was
    uint32_t snd0, snd_seen, snd_us;    // the sample the ring's count 0 is; what core 1 had taken, and when it last took any
    uint32_t late, late_run, dry, flip_frame, flip_us, poll_frame;
    uint8_t colours;                    // 1: 32768, 2: 4096 (0: what the file says)
    uint8_t few;                        // the file: made for 4096
    uint8_t ch, work, all_sent, num, paused, first, back, single;
    int row;
    // where it goes
    int slot, mode, ow, oh;
    uint32_t at[2]; uint8_t *lo[2], *hi[2]; // its drawings; [back] is the one not shown
    uint8_t to_key;                     // nothing is decoded before a key picture
    uint8_t redo, now;                  // the last picture is to be drawn again, at another size; it is being, to be shown at once
    uint8_t d; uint32_t d_pic; uint64_t d_due; fc_t dot;    // the drawing: its state, its picture, when that is due, where it is
    const uint8_t *test; uint32_t test_n, test_at, test_us, sum; int test_kbs; bool sums;
    // the console's: times (us) and counts
    uint32_t n_pics, us_dec, us_max, n_slow, n_shown;
    uint8_t keep[FILM_KEEP(512)], slow[FILM_STRIP];     // (slow: the strip when there is no SRAM to be had)
    uint8_t flag[FC_MAXDOTS / 64 + 64]; fc_mv_t mv[FC_MAXDOTS / 64 + 64];
} film_t;
_Static_assert(sizeof(film_t) <= 0x10000u, "film_t's 64K");
#define F ((film_t *)(void *)hal_card_private(STATE))

volatile uint8_t film_on, film_snd;
static volatile uint8_t film_state, snd_in;
static uint8_t film_num;
static volatile uint32_t pcm_wr, pcm_rd;            // core 0 puts, core 1 takes
static volatile uint16_t snd_step, snd_vol = 256;   // samples x 1024 for each of HDMI's

// The drawing being made. Core 1 makes it, a row at a time between its other jobs, while core 0 decodes the next picture;
// core 0 does it itself when there is no SRAM for core 1 to work in (and in the emulator).
static struct { volatile uint8_t go, in, done; uint8_t e, few; int16_t y, ow, oh, stride; uint8_t *lo, *hi, *strip; uint32_t us; } J;
static void rows(int n) {
    const int to = J.y + n < J.oh ? J.y + n : J.oh;
    (J.e ? film_dots_e : film_dots)(&((film_t *)(void *)hal_card_private(STATE))->dot, J.lo, J.hi, J.ow, J.oh, J.stride, J.y, to, J.few, J.strip);
    J.y = (int16_t)to;
    if (to == J.oh) { __atomic_thread_fence(__ATOMIC_SEQ_CST); J.done = 1; J.go = 0; }
}
void film_let_go(void) {                            // core 1 out of the code and the SRAM that change now (core 0 sets it to work again)
    J.go = 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    while (J.in) { }
}

static uint32_t us_now(void) { return (uint32_t)(hal_now_cycles() / 4); }
bool UB_FAST(film_draws)(void) { return J.go; }
void film_core1(void) {
    J.in = 1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (J.go) { const uint32_t t = us_now(); rows(1); J.us += us_now() - t; }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    J.in = 0;
}
static void sound_off(void) { film_snd = 0; __atomic_thread_fence(__ATOMIC_SEQ_CST); while (snd_in) {} }
// the picture's bytes in the ring
static uint8_t ring(uint32_t at) { return hal_card_private(FILM_RING)[at & RMASK]; }
static uint32_t r16(uint32_t at) { return ring(at) | (uint32_t)ring(at + 1) << 8; }
static uint32_t r32(uint32_t at) { return r16(at) | r16(at + 2) << 16; }
static uint32_t packet(const film_t *s, uint32_t at) {  // the whole packet's length if it is all there, else 0
    if (s->wr - at < 6) return 0;
    const uint32_t n = 4 + (r32(at) & 0xFFFFFFu);
    return s->wr - at >= n ? n : 0;
}

int film_open(void) {
    if (hal_card_memory_size() < 0x800000u) return 0;
    prog_close(); pict_close();                     // (their place is this one, and core 0 has turns for one)
    sound_off(); film_let_go(); J.us = 0;
    film_t *s = F;
    memset(s, 0, sizeof *s);
    if (!++film_num) film_num = 1;
    s->slot = 255; s->num = film_num;
    pcm_wr = pcm_rd = 0; snd_vol = 256;
    film_state = FILM_HEAD; film_on = 1;
    return film_num;
}
void film_close(void) {
    if (!film_on) return;
    sound_off(); film_let_go();
    if (F->mode && F->at[0] < 0x10000u && !F->single && !F->back) { v9990_lock(); v9990_set_reg(17, 0); v9990_set_reg(18, v9990_get_reg(18) & 0xC0); v9990_unlock(); }  // (the V9990 at its first picture again)
    film_on = 0; film_state = FILM_NONE;
    hal_card_private_end();                         // (nothing of it comes out of the cache later, over someone else's)
}
uint8_t *film_room(uint32_t *n) {
    film_t *s = F;
    const uint32_t old = (int32_t)(s->au - s->rd) < 0 ? s->au : s->rd;      // (the pictures may be ahead of the sound)
    const uint32_t room = FILM_RING_SIZE - (s->wr - old), to = FILM_RING_SIZE - (s->wr & RMASK);
    *n = !film_on ? 0 : room < to ? room : to;
    return hal_card_private(FILM_RING) + (s->wr & RMASK);
}
void film_put(uint32_t n) { F->wr += n; }

bool film_show(int slot, int mode, int w, int h, const uint32_t at[2], uint8_t *const lo[2], uint8_t *const hi[2]) {
    static const uint16_t line[7] = { 0, 256, 256, 512, 512, 1024, 1024 };
    if (!film_on || mode < 1 || mode > 6 || (mode & 1) || w < 8 || h < 1 || w > line[mode] || h > 1024) return false;   // (16 bits a dot)
    const uint32_t size = (uint32_t)line[mode] * (uint32_t)h, a = at[0], b = at[1];
    const bool vram = a < 0x10000u && !(a & 255) && mode == 2 && a + size <= 0x10000u && (b == a || b == a + 0x10000u);  // the V9990's own picture, 256 dots a line (or two, one under the other)
    if (!vram && ((a | b) & 3 || a < 0x80000u || b < 0x80000u || a + 0x40000u + size > FILM_MEM || b + 0x40000u + size > FILM_MEM)) return false;
    film_t *s = F;
    film_let_go(); s->d = D_NONE; s->now = 0;
    // black around it: each picture's 64K from its own address (on the card the first is in SRAM, the second in PSRAM)
    if (vram) for (int k = 0; k < (b == a ? 1 : 2); k++)
        for (uint32_t i = 0; i < 0x10000u; i += 4) { *(volatile uint32_t *)(void *)(lo[k] - a + i) = 0; *(volatile uint32_t *)(void *)(hi[k] - a + i) = 0; }
    s->slot = slot; s->mode = mode; s->ow = w & ~3; s->oh = h; s->at[0] = a; s->at[1] = b;
    s->single = a == b; s->back = s->single ? 0 : 1;
    for (int i = 0; i < 2; i++) { s->lo[i] = lo[i]; s->hi[i] = hi[i]; }
    s->redo = s->n_pics != 0;
    return true;
}
uint32_t film_page(int slot, uint32_t a) {
    if (!film_on) return a;
    const film_t *s = F;
    if (s->slot != slot || s->single) return a;
    const uint32_t size = (128u << ((s->mode + 1) / 2)) * (uint32_t)s->oh, back = s->at[s->back], front = s->at[!s->back];
    return a >= back && a < back + size ? a - back + front : a;
}
// from the packet put next: picture v (a key picture)
static void restart(film_t *s, uint32_t v) {
    sound_off(); film_let_go();
    s->rd = s->au = s->wr = 0; s->skip = 0; s->all_sent = 0; s->first = s->to_key = 1;
    s->pic = s->apic = v;
    s->t = (uint64_t)v * 100000000u / s->f100;
    s->snd0 = 2 * (uint32_t)((uint64_t)v * s->rate * 50u / s->f100);
    pcm_wr = pcm_rd = 0; s->snd_seen = 0;
    s->work = W_IDLE; s->late_run = 0; s->shown = v; s->d = D_NONE; if (s->now) s->redo = 1; s->now = 0;
    film_state = FILM_FILL;
}
void film_ctrl(int what, uint32_t v) {
    if (!film_on) return;
    film_t *s = F;
    switch (what) {
    case 0: film_close(); break;
    case 1: s->paused = 0; if (film_state == FILM_PAUSE) film_state = FILM_FILL; break;
    case 2: s->paused = 1; if (film_state == FILM_PLAY || film_state == FILM_FILL) { sound_off(); film_state = FILM_PAUSE; } break;
    case 3: s->all_sent = 1; break;
    case 4: snd_vol = (uint16_t)(v > 256 ? 256 : v); break;
    case 5: if (film_state >= FILM_FILL && film_state <= FILM_END && v < s->pics) restart(s, v); break;
    case 6: s->colours = v > 2 ? 0 : (uint8_t)v; if (s->mode && s->n_pics) s->redo = 1; break;
    default: break;
    }
}
void film_status(uint8_t o[20]) {
    memset(o, 0, 20);
    if (!film_on) return;
    const film_t *s = F;
    const uint32_t room = (FILM_RING_SIZE - (s->wr - ((int32_t)(s->au - s->rd) < 0 ? s->au : s->rd))) >> 8;
    const uint16_t v[5] = { s->f.w, s->f.h, (uint16_t)s->shape, (uint16_t)s->f100, (uint16_t)s->late };
    o[0] = s->num; o[1] = s->first && film_state <= FILM_FILL ? FILM_HEAD : film_state; if (s->redo | s->now) o[1] |= 128;
    o[2] = (uint8_t)room; o[3] = (uint8_t)(room >> 8);
    o[4] = (uint8_t)s->shown; o[5] = (uint8_t)(s->shown >> 8); o[6] = (uint8_t)(s->shown >> 16);
    o[7] = (uint8_t)s->pics; o[8] = (uint8_t)(s->pics >> 8); o[9] = (uint8_t)(s->pics >> 16);
    for (int i = 0; i < 5; i++) { o[10 + i * 2] = (uint8_t)v[i]; o[11 + i * 2] = (uint8_t)(v[i] >> 8); }
}

// ---------------------------------------------------------------- the file's head
static void head(film_t *s) {
    if (s->wr < FC_HEAD) return;
    static const char magic[8] = FC_MAGIC;
    for (uint32_t i = 0; i < 8; i++) if (ring(i) != (uint8_t)magic[i]) { film_state = FILM_BAD; return; }
    fc_t *f = &s->f;
    const uint32_t w = r16(8), h = r16(10);
    s->f100 = r16(12); s->shape = r16(14); s->pics = r32(16); s->rate = r16(20); s->ch = ring(22); s->few = ring(23) == 12; s->skip = r32(32); s->data_rate = r32(40);
    const uint32_t big = r32(36);
    if (w < 32 || w > 512 || h < 16 || h > 256 || (w | h) & 15 || w * h > FC_MAXDOTS || s->f100 < 100 || s->f100 > 6000 || !s->pics || s->pics > 0xFFFFFFu
        || (s->rate && (s->rate < 4000 || s->rate > 48000 || s->ch < 1 || s->ch > 2)) || s->skip < FC_HEAD || big > FILM_RING_SIZE - 65536u) { film_state = FILM_BAD; return; }
    f->w = (uint16_t)w; f->h = (uint16_t)h; f->mbw = (uint16_t)(w / 16); f->mbh = (uint16_t)(h / 16);
    f->cur = hal_card_private(REF0); f->ref = hal_card_private(REF1); f->flag = s->flag; f->mv = s->mv;
    memset(f->cur, 0, w * h); memset(f->cur + w * h, 128, w * h / 2);    // (black)
    memset(f->ref, 0, w * h); memset(f->ref + w * h, 128, w * h / 2);
    hal_card_private_end();                         // (to the chip now: the pictures are written past the cache, and black out of it later would go over them)
    s->need = s->data_rate + s->data_rate / 4;      // (1.25 seconds of it)
    if (s->need < big + 4096) s->need = big + 4096;
    if (s->need > FILM_RING_SIZE - 32768u) s->need = FILM_RING_SIZE - 32768u;
    snd_step = (uint16_t)((s->rate * 1024u + SOUND_RATE / 2) / SOUND_RATE);
    s->first = s->to_key = 1; s->rd = 0;
    film_state = FILM_FILL;
}
// a picture's sound into the samples' ring, if it has room and the packet is there
static uint32_t sound_ahead(film_t *s) {
    if (s->apic >= s->pics) return 0;
    const uint32_t n = packet(s, s->au);
    if (!n) return 0;
    if (!s->rate) { s->au += n; s->apic++; return 1; }
    const uint32_t bytes = r16(s->au + 4), each = bytes / s->ch;
    if (bytes + 6 > n || each < 4) { s->au += n; s->apic++; return 1; }
    const uint32_t k = (each - 4) * 2;
    if (k > PCM_N) { film_state = FILM_BAD; return 0; }
    if (PCM_N - 16 - (pcm_wr - pcm_rd) < k) return 0;
    int16_t (*const p)[2] = (int16_t (*)[2])(void *)hal_card_private(PCM);
    for (uint32_t c = 0; c < s->ch; c++) {
        uint32_t at = s->au + 6 + c * each, to = pcm_wr;
        int pred = (int16_t)r16(at), idx = fc_clip(ring(at + 2), 0, 88);
        at += 4;
        for (uint32_t i = 0; i < k; i += 2, to += 2) {
            const unsigned v = ring(at++);
            const int a = fc_ima(&pred, &idx, v & 15), b = fc_ima(&pred, &idx, v >> 4);
            p[to % PCM_N][c] = (int16_t)a; p[(to + 1) % PCM_N][c] = (int16_t)b;
            if (s->ch == 1) { p[to % PCM_N][1] = (int16_t)a; p[(to + 1) % PCM_N][1] = (int16_t)b; }
        }
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    pcm_wr += k;
    s->au += n; s->apic++;
    return 20 + k * s->ch / 8;
}

// ---------------------------------------------------------------- core 0, between commands
// the film's time now: core 1's samples while it takes them, else the clock's
static void clock_on(film_t *s) {
    const uint32_t now = us_now(), d = now - s->us0;
    if ((int32_t)d < 0) return;                     // (the emulator's clock may be a little behind where it was)
    s->us0 = now;
    if (film_state != FILM_PLAY) return;
    s->t += d;
    if (!s->rate) return;
    const uint32_t got = pcm_rd;
#if !(defined(UB_DEVICE) && UB_DEVICE)              // the emulator makes the sound a stretch at a time: by the clock, and the sound to it
    const uint32_t k = (uint32_t)(s->t * s->rate / 1000000u) - s->snd0;
    const int32_t off = (int32_t)(k - got), most = (int32_t)(s->rate / 5);
    if (off > most || off < -most) pcm_rd = (int32_t)(k - pcm_wr) > 0 ? pcm_wr : k;
#else
    const uint64_t at = (uint64_t)(s->snd0 + got) * 1000000u / s->rate;
    if (got != s->snd_seen) { s->snd_seen = got; s->snd_us = now; }
    if (now - s->snd_us < 60000u) {                 // it is being heard: the pictures go with it
        const int64_t off = (int64_t)(at - s->t);
        if (off > 40000 || off < -40000) s->t = at; else s->t += off / 16;
    } else {                                        // (no sound on HDMI, or it has run out: as if it had been)
        const uint32_t k = (uint32_t)(s->t * s->rate / 1000000u) - s->snd0;
        if ((int32_t)(k - got) > 0) { pcm_rd = (int32_t)(k - pcm_wr) > 0 ? pcm_wr : k; s->snd_seen = pcm_rd; }
    }
#endif
}
static void go(film_t *s) {                         // enough is there: on with it
    s->us0 = s->snd_us = us_now();
    film_state = FILM_PLAY;
    if (s->rate) film_snd = 1;
}
static void flip(film_t *s) {
    if (s->mode && s->at[0] < 0x10000u && !s->single) { v9990_lock(); v9990_set_reg(17, 0); v9990_set_reg(18, (v9990_get_reg(18) & 0xC0) | s->back); v9990_unlock(); }
    else if (s->slot < 8 && !s->single) v9990_overlay_move(s->slot, hal_card_memory() + s->at[!s->back], hal_card_memory() + s->at[s->back], (uint32_t)(128 << ((s->mode + 1) / 2)) * (uint32_t)s->oh);
    if (!s->single) s->back = !s->back;
    s->flip_frame = v9990_display_frame(); s->flip_us = us_now();
    v9990_touch();
}
static uint8_t *strip(film_t *s, uint32_t at_) {    // SRAM: the 3D part's place, if it is free (it comes back by itself)
    uint8_t *at; uint32_t n;
    if (place_lend(&at, &n, false) && n >= at_ + FILM_STRIP) return at + at_;
    s->n_slow++;
    return 0;
}
static void draw(film_t *s, uint8_t *from) {        // the picture at `from` into the drawing that is not shown
    s->dot.w = s->f.w; s->dot.h = s->f.h; s->dot.cur = from;
    J.lo = s->lo[s->back]; J.hi = s->hi[s->back]; J.ow = (int16_t)s->ow; J.oh = (int16_t)s->oh; J.stride = (int16_t)(128 << ((s->mode + 1) / 2));
    J.few = s->colours ? s->colours == 2 : s->few;
    J.y = 0; J.done = 0;
    s->d = D_RUN;
}
static uint32_t drawing(film_t *s) {                // set to work, or on with it -> what it costs core 0
    J.e = engine_now == ENGINE_SYMBOS;
    J.strip = strip(s, FILM_STRIP);
    const bool core1 = DRAW_CORE1 && J.strip;
    if (!J.strip) J.strip = s->slow;
    memset(J.strip, 0xFF, FILM_DOTS_HAVE);          // (nothing in it yet)
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (core1) { J.go = 1; return 0; }
    rows(16);
    return DRAW_CORE1 ? 16u * ((uint32_t)s->ow / 9 + 35) : 100;
}
static bool draw_free(const film_t *s) {            // what was shown before the last flip is no longer on screen
    return s->d == D_NONE && (s->single || v9990_display_frame() != s->flip_frame || us_now() - s->flip_us >= 40000u);
}
static uint32_t work(film_t *s) {                  // -> its cost
    fc_t *const f = &s->f;
    // the drawing
    if (s->d == D_RUN) {
        if (!J.done) { if (!J.go) { const uint32_t c = drawing(s); if (c) return c; } }
        else if (s->now) { flip(s); s->now = 0; s->d = D_NONE; }
        else s->d = D_DONE;
    }
    if (s->d == D_DONE) {                           // shown at its time; the V9990's own picture between two of HDMI's
        const uint32_t fr = v9990_display_frame();
        const bool fresh = fr != s->poll_frame || s->at[0] >= 0x10000u;
        s->poll_frame = fr;
        if (s->first || (film_state == FILM_PLAY && s->t >= s->d_due && (fresh || s->t > s->d_due + 25000u))) {
            if (s->mode) flip(s);
            s->n_shown++; s->late_run = 0; s->first = 0; s->d = D_NONE;
            if (s->d_pic > s->shown) s->shown = s->d_pic;
        }
    }
    if (s->redo && s->d != D_RUN && s->n_pics) {
        s->d = D_NONE;
        if (draw_free(s)) { s->redo = 0; s->now = 1; draw(s, s->work == W_SQUARES ? f->ref : f->cur); }
    }
    // the next picture
    switch (s->work) {
    case W_IDLE: {
        if (s->pic >= s->pics) {
            if (film_state == FILM_PLAY && s->d == D_NONE && s->t >= (uint64_t)s->pics * 100000000u / s->f100) { sound_off(); film_state = FILM_END; }
            return 0;
        }
        s->due = (uint64_t)s->pic * 100000000u / s->f100;
        const uint32_t n = packet(s, s->rd);
        if (!n) {
            if (s->all_sent) { if (s->d == D_NONE && film_state != FILM_PAUSE) { sound_off(); film_state = FILM_END; } }     // (the file is cut short)
            else if (film_state == FILM_PLAY && s->t >= s->due) { sound_off(); s->dry++; film_state = FILM_FILL; }  // it came too slowly: wait for some more
            return 0;
        }
        const uint32_t kind = ring(s->rd + 3), snd = r16(s->rd + 4);
        const bool same = kind & FC_SAME, key = kind & FC_KEY;
        if (same || snd + 7 > n || (s->to_key && !key)) {                       // nothing to decode
            s->rd += n; s->pic++;
            return 5;
        }
        if (s->d == D_RUN && s->dot.cur == f->ref) return 0;                    // (its place is still being drawn from)
        s->to_key = 0;
        uint8_t *const t = f->cur; f->cur = f->ref; f->ref = t;
        fc_begin(f, hal_card_private(FILM_RING), s->rd + 6 + snd, RMASK, n - 6 - snd, key);
        s->work = W_SQUARES; s->row = 0;
        return 20;
    }
    case W_SQUARES: {
        uint8_t *const at = strip(s, 0);
        (engine_now == ENGINE_SYMBOS ? film_squares_e : film_squares)(f, s->row, at ? at : s->slow, s->keep, hal_card_memory() + (f->cur == hal_card_private(REF0) ? REF0 : REF1));
        if (++s->row == f->mbh) {
            hal_card_cached(f->cur == hal_card_private(REF0) ? REF0 : REF1, f->w * f->h * 3u / 2);   // (written past the cache: what it holds of it is old)
            s->rd += packet(s, s->rd); s->row = 0; s->n_pics++;
            if (s->sums) for (uint32_t i = 0; i < f->w * f->h * 3u / 2; i += 4) s->sum = (s->sum ^ fc_rd4(f->cur + i)) * 16777619u;
            s->work = W_READY;
        }
        return f->mbw * 97u;
    }
    default:                                        // W_READY
        if (film_state == FILM_PLAY && s->t > s->due + 100000000u / s->f100 && s->late_run < 5 && !s->first) { s->late++; s->late_run++; s->pic++; s->work = W_IDLE; return 5; }    // (too late to be seen: on to the next)
        if (s->redo || !draw_free(s)) return 0;
        s->d_pic = s->pic++; s->d_due = s->due; s->work = W_IDLE;
        if (s->mode) draw(s, f->cur); else s->d = D_DONE;
        return 5;
    }
}
void film_test(const uint8_t *file, uint32_t n, int kbs, bool sums) {
    if (!film_open()) return;
    film_t *s = F;
    s->test = file; s->test_n = n; s->test_kbs = kbs; s->test_us = us_now(); s->sums = sums; s->sum = 2166136261u;
}
static __attribute__((noinline)) void test_feed(film_t *s) {
    uint32_t m, may = s->test_n - s->test_at;
    uint8_t *const to = film_room(&m);
    if (s->test_kbs) {
        may = (uint32_t)((uint64_t)(us_now() - s->test_us) * (uint32_t)s->test_kbs / 977u);
        if (may < 4096) return;
        s->test_us = us_now();
        if (may > s->test_n - s->test_at) may = s->test_n - s->test_at;
    } else if (may > 4096) may = 4096;
    if (m > may) m = may;
    memcpy(to, s->test + s->test_at, m);
    film_put(m);
    if ((s->test_at += m) == s->test_n) { s->test = 0; s->all_sent = 1; }
}
uint32_t film_task(void) {
    film_t *s = F;
    if (s->test) test_feed(s);
    if (film_state == FILM_HEAD) { head(s); return film_state == FILM_HEAD ? 0 : 500; }
    if (film_state == FILM_BAD) return 0;
    if (s->skip) {                                  // (the head and the list of key pictures: passed over)
        const uint32_t n = s->wr - s->rd < s->skip ? s->wr - s->rd : s->skip;
        s->rd += n; s->skip -= n; s->au = s->rd;
        if (s->skip) return 0;
    }
    clock_on(s);
    if (film_state == FILM_FILL && !s->first) {
        if (s->paused) film_state = FILM_PAUSE;
        else if (s->d == D_DONE || s->work == W_READY || s->pic >= s->pics || s->all_sent) {
            const uint32_t have = s->wr - s->rd;
            if (have >= s->need || s->all_sent || have > FILM_RING_SIZE - 32768u) go(s);
        }
    }
    if (film_state == FILM_PLAY) {                  // (the picture there is now, also when it is only the last one again)
        const uint32_t k = (uint32_t)(s->t * s->f100 / 100000000u);
        if (k > s->shown && s->pic) s->shown = k < s->pic ? k : s->pic - 1;
    }
    const uint32_t a = film_state == FILM_END ? 0 : sound_ahead(s);
    if (a > 1) return a;
    const uint8_t was = s->work;
    const uint32_t t0 = us_now(), c = work(s);
    if (c) {
        const uint32_t d = us_now() - t0;
        if (was == W_SQUARES) s->us_dec += d;
        if (d > s->us_max) s->us_max = d;
    }
    return c;
}
void film_stats(char *out, int n) {
    if (!film_on) { snprintf(out, (size_t)n, "no film\n"); return; }
    film_t *s = F;
    const uint32_t k = s->n_pics ? s->n_pics : 1;
    snprintf(out, (size_t)n, "film %u state %u: %u x %u, picture %lu of %lu, time %lu ms, %lu bytes waiting, late %lu, ran dry %lu\n"
             "a picture: %lu us decoding, %lu drawing (%d x %d), %lu shown; %lu pieces without SRAM; the longest piece %lu us; sound %lu made %lu taken; sum %08lx over %lu\n", s->num, film_state, s->f.w, s->f.h,
             (unsigned long)s->shown, (unsigned long)s->pics, (unsigned long)(s->t / 1000u), (unsigned long)(s->wr - s->rd), (unsigned long)s->late, (unsigned long)s->dry,
             (unsigned long)(s->us_dec / k), (unsigned long)(J.us / (s->n_shown + 1)), s->ow, s->oh, (unsigned long)s->n_shown, (unsigned long)s->n_slow, (unsigned long)s->us_max, (unsigned long)pcm_wr, (unsigned long)pcm_rd, (unsigned long)s->sum, (unsigned long)s->n_pics);
    s->us_max = 0;
}

// ---------------------------------------------------------------- core 1: 8 of HDMI's samples (while film_snd)
void film_sound(int32_t out[8][2]) {
    static uint32_t part;                           // between two samples, x 1024
    snd_in = 1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (film_snd) {
        const int16_t (*const p)[2] = (const int16_t (*)[2])(void *)hal_card_private(PCM);
        uint32_t rd = pcm_rd;
        const uint32_t wr = pcm_wr, step = snd_step;
        const int32_t vol = snd_vol * sound_gain[VOL_PCM] / 128;
        for (int i = 0; i < 8 && wr - rd >= 2 && wr - rd <= PCM_N; i++) {
            const int16_t *const a = p[rd % PCM_N], *const b = p[(rd + 1) % PCM_N];
            for (int e = 0; e < 2; e++) out[i][e] += (a[e] * (int32_t)(1024 - part) + b[e] * (int32_t)part) / 1024 * vol / 256;
            part += step; rd += part >> 10; part &= 1023;
        }
        pcm_rd = rd;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    snd_in = 0;
}
