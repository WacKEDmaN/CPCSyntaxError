// prog.c - see prog.h
#include "prog.h"
#include "card_prog.h"
#include "engine.h"
#include "film.h"
#include "pict.h"
#include "hal.h"
#include "copro.h"
#include "opl4.h"
#include "opl4io.h"
#include "sound.h"
#include "v9990_port.h"
#include "dvi.h"
#include <stdio.h>
#include <string.h>

volatile uint8_t prog_on, prog_snd;
uint8_t prog_direct = 1;

// ---- a room for the music: more low end, a chorus and a reverb, as a sound card's effects chip (h_opl's -4)
typedef struct {
    int32_t lo[2], hi[2], in, w0[2], w1[2], damp[4]; uint32_t lfo, n; uint16_t at[4], ap[2];
    int16_t cho[1024], comb[4][1024], all[2][256];
} fx_t;
static int32_t fx_wet;                       // 0: none; 8 as it is meant
static inline int32_t fx_16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static inline int32_t fx_knee(int32_t v) { return v > 18000 ? 18000 + (v - 18000) / 3 : v < -18000 ? -18000 + (v + 18000) / 3 : v; }
static void prog_fx(fx_t *f, int32_t out[8][2], int32_t wet) {
    static const uint16_t len[4] = { 691, 787, 907, 1013 }, alen[2] = { 113, 163 };      // (at 24 kHz: 29 to 42 ms)
    int32_t l0 = f->lo[0], l1 = f->lo[1], h0 = f->hi[0], h1 = f->hi[1];
    uint32_t n = f->n;
    // where the chorus's two readers are now: 13 ms behind, +-2.5, against each other, once up and down in 1.7 s
    f->lfo += 8u * 52600u;
    const uint32_t tri = (f->lfo >> 31 ? ~f->lfo : f->lfo) >> 15;           // 0-65535
    const uint32_t d0 = (504u << 8) + (tri * 240u >> 8), d1 = (504u << 8) + ((65535u - tri) * 240u >> 8);
    for (int k = 0; k < 8; k++, n++) {
        int32_t l = out[k][0], r = out[k][1];
        l0 += (l - l0) >> 5; l1 += (r - l1) >> 5;                           // (240 Hz)
        h0 += (l - h0) >> 1; h1 += (r - h1) >> 1;                           // (5 kHz)
        const int32_t m = (l - l0 + r - l1) >> 1;                           // (neither gets the bass: it stays tight)
        f->cho[n & 1023] = (int16_t)fx_16(m);
        const uint32_t p0 = (n << 8) - d0, p1 = (n << 8) - d1;
        const int32_t a0 = f->cho[(p0 >> 8) & 1023], a1 = f->cho[((p0 >> 8) + 1) & 1023], b0 = f->cho[(p1 >> 8) & 1023], b1 = f->cho[((p1 >> 8) + 1) & 1023];
        const int32_t c0 = a0 + ((a1 - a0) * (int32_t)(p0 & 255) >> 8), c1 = b0 + ((b1 - b0) * (int32_t)(p1 & 255) >> 8);
        l += (l0 >> 1) + ((l - h0) * 5 >> 3) + (c0 * wet >> 5);
        r += (l1 >> 1) + ((r - h1) * 5 >> 3) + (c1 * wet >> 5);
        if (n & 1) {                                                        // the reverb: every other sample, straight lines between
            const int32_t in = (f->in + m) >> 2;
            int32_t s0 = 0, s1 = 0;
            for (int i = 0; i < 4; i++) {
                int16_t *const q = &f->comb[i][f->at[i]]; const int32_t v = *q;
                f->damp[i] += (v - f->damp[i]) * 5 >> 3;
                *q = (int16_t)fx_16(in + (f->damp[i] * 205 >> 8));
                if (++f->at[i] >= len[i]) f->at[i] = 0;
                s0 += v; s1 += i & 1 ? -v : v;
            }
            int32_t s[2] = { s0 >> 1, s1 >> 1 };
            for (int i = 0; i < 2; i++) {
                int16_t *const q = &f->all[i][f->ap[i]]; const int32_t v = *q, x = fx_16(s[i] + (v >> 1));
                *q = (int16_t)x; s[i] = v - (x >> 1);
                if (++f->ap[i] >= alen[i]) f->ap[i] = 0;
                f->w0[i] = f->w1[i];
            }
            f->w1[0] = s[0] + (s[1] >> 1); f->w1[1] = s[0] - (s[1] >> 1);
            l += f->w0[0] * wet >> 5; r += f->w0[1] * wet >> 5;
        } else { f->in = m; l += (f->w0[0] + f->w1[0]) * wet >> 6; r += (f->w0[1] + f->w1[1]) * wet >> 6; }
        out[k][0] = fx_knee(l); out[k][1] = fx_knee(r);
    }
    f->lo[0] = l0; f->lo[1] = l1; f->hi[0] = h0; f->hi[1] = h1; f->n = n;
}
#if defined(UB_DEVICE) && UB_DEVICE
#include "hardware/timer.h"
#include "hardware/sync.h"
#define OPL_AT   0x674000u                   // the OPL4's registers as the CPC has them, while the program has the chip (OPL4_KEEP)
#define FX_AT    0x670000u                   // the music's room (pictures from files have this place otherwise: none is open meanwhile)
#define KEEP_AT  0x680000u                   // what its SRAM held while that is lent to a 3D command
#define STATE_AT 0x690000u
#define OPLQ 640u
#define QUEUE_AT 0x692000u               // the picture handed over: the program draws its next one meanwhile
#define QUEUE_MAX 64000u
#define PAL_AT(h) ((uint16_t *)(CARD_PLACE_AT + (h)->place_n))   // its colours: SRAM, behind the program's
extern uint8_t __engine_film[], __engine_film_at[], __engine_film_end[];     // the SymbOS engine's film code: its place is the program's meanwhile

typedef struct { const uint8_t *p; uint32_t n, at, step; int32_t l, r; } chan_t;
typedef struct {
    card_host_t host;
    uint32_t sp, lim;
    uint8_t state, have, lost, ended, wrong; uint32_t f_pc, f_lr, f_why, f_at;
    // its pictures
    int slot, mode, ow, oh; uint32_t at[2]; uint8_t *lo[2], *hi[2];
    uint8_t single, back, had_opl, flips;
    uint32_t flip_frame, flip_us;
    // large pictures (ix) are not made for the overlay: it is told to show them as they are, colour numbers and all. Three of them, so that
    // nothing waits: ix_on is shown, ix_next made and shown from HDMI's next picture on, ix_at being copied
    uint8_t ix, ix_on, ix_at;
    const uint8_t *px; int w, h; volatile uint8_t queued;
    // sound
    volatile chan_t ch[8];
    volatile uint32_t oq_in, oq_out; volatile uint8_t quiet;
    struct { uint32_t t, w; } oq[OPLQ];
    uint16_t keys[32]; uint8_t k_in, k_out;
    char args[64];
    uint32_t frames, us_run, us_max, t0, turns, us_draw, us_wall, j0, moved;
} prog_t;
_Static_assert(sizeof(prog_t) <= 0x2000u, "prog_t's 8K");
// Their colours, for the line drawer (0, black, when the engine is loaded): and one is ready for HDMI's next picture (dvi.c asks)
static uint16_t ix_colours[256] UB_ENGINE_SYM_DATA;
volatile uint8_t prog_flip UB_ENGINE_SYM_DATA;
static volatile uint8_t ix_next UB_ENGINE_SYM_DATA;   // (1 to 3, 0 none. In SRAM: an exchange in card memory never ends)
#define IX_MAX 65536u
#define P ((prog_t *)(void *)hal_card_private(STATE_AT))
#define H ((const card_prog_t *)CARD_PROG_AT)

static volatile uint32_t turn_end;
// The picture being copied by core 1: a row at a time among its other jobs
static struct { volatile uint8_t go, in, idle; volatile int16_t next, done; } J;   // (its rows: j_rows)
static uint8_t *ix_buf(const prog_t *p, unsigned i) { return i & 1 ? p->hi[i >> 1] : p->lo[i >> 1]; }     // (each a quarter of the two drawings: 128 K or more)
static inline int j_rows(const prog_t *p) { return p->ix ? p->h : p->oh; }
//   // (idle: the program waits for it, so core 0 takes rows too)

void prog_let_go(void) {
    if (!prog_on) return;
    const uint8_t was = J.go;
    J.go = 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    while (J.in) { }
    prog_t *const p = P;
    if (p->have) { memcpy(hal_card_private(KEEP_AT), (const void *)CARD_PLACE_AT, H->place_n + 512u); p->have = 0; p->lost = 1 | (was ? 2 : 0); p->moved++; }
}

bool UB_FAST(prog_draws)(void) { return J.go; }
// 4 dots: their low bytes, their high bytes
#define PUT4 do { *lo++ = (a & 0xFF) | (a >> 8 & 0xFF00) | (b & 0xFF) << 16 | (b & 0xFF0000) << 8; \
                  *hi++ = (a >> 8 & 0xFF) | (a >> 16 & 0xFF00) | (b & 0xFF00) << 8 | (b & 0xFF000000u); } while (0)
#define MIX(p, q) (((p) & (q)) + ((((p) ^ (q)) & 0x7BDE7BDEu) >> 1))    // half and half, two dots at a time
static UB_ENGINE_SYM void a_row(prog_t *p, int y) {     // (SRAM: its engine is there whenever a program runs)
    if (p->ix) {
        const uint32_t *f = (const uint32_t *)(const void *)(p->px + y * p->w); uint32_t *d = (uint32_t *)(void *)(ix_buf(p, p->ix_at) + y * p->w);
        for (int n = p->w / 16; n > 0; n--, f += 4, d += 4) { const uint32_t a = f[0], b = f[1], c = f[2], e = f[3]; d[0] = a; d[1] = b; d[2] = c; d[3] = e; }
        for (int n = p->w % 16 / 4; n > 0; n--) *d++ = *f++;
        return;
    }
    const int ow = p->ow, stride = 128 << ((p->mode + 1) / 2), at = y * p->h / p->oh;
    const uint8_t *s = p->px + at * p->w, *t = p->oh < p->h && at + 1 < p->h ? s + p->w : 0;     // made lower: two rows in one, or thin letters lose parts
    uint32_t *lo = (uint32_t *)(void *)(p->lo[p->back] + y * stride), *hi = (uint32_t *)(void *)(p->hi[p->back] + y * stride);
    const uint16_t *const c = PAL_AT(H);
    if (ow == p->w && !t) for (int x = 0; x < ow; x += 4, s += 4) {
        const uint32_t a = c[s[0]] | (uint32_t)c[s[1]] << 16, b = c[s[2]] | (uint32_t)c[s[3]] << 16;
        PUT4;
    } else if (ow == p->w) for (int x = 0; x < ow; x += 4, s += 4, t += 4) {
        uint32_t a = c[s[0]] | (uint32_t)c[s[1]] << 16, b = c[s[2]] | (uint32_t)c[s[3]] << 16;
        const uint32_t a2 = c[t[0]] | (uint32_t)c[t[1]] << 16, b2 = c[t[2]] | (uint32_t)c[t[3]] << 16;
        a = MIX(a, a2); b = MIX(b, b2);
        PUT4;
    } else {
        const uint32_t step = ((uint32_t)p->w << 16) / (uint32_t)ow;
        uint32_t u = step / 2;
        for (int x = 0; x < ow; x += 4) {
            const uint32_t i = u >> 16, j = (u + step) >> 16, k = (u + 2 * step) >> 16, l = (u + 3 * step) >> 16; u += 4 * step;
            uint32_t a = c[s[i]] | (uint32_t)c[s[j]] << 16, b = c[s[k]] | (uint32_t)c[s[l]] << 16;
            if (t) { const uint32_t a2 = c[t[i]] | (uint32_t)c[t[j]] << 16, b2 = c[t[k]] | (uint32_t)c[t[l]] << 16; a = MIX(a, a2); b = MIX(b, b2); }
            PUT4;
        }
    }
}
static void rows(prog_t *p, int n) {                // (both cores: each takes the next row there is)
    const int all = j_rows(p);
    while (n-- > 0 && J.go) {
        const int y = __atomic_fetch_add(&J.next, 1, __ATOMIC_ACQ_REL);
        if (y >= all) { J.next = (int16_t)all; return; }
        a_row(p, y);
        __dsb();
        if (__atomic_add_fetch(&J.done, 1, __ATOMIC_ACQ_REL) == all) {
            p->us_wall += timer_hw->timerawl - p->j0;
            if (p->ix) ix_next = p->ix_at + 1u;
            __dmb(); p->flip_us = timer_hw->timerawl; prog_flip = 1; J.go = 0;
        }
    }
}
void prog_core1(void) {
    J.in = 1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (J.go) {
        const uint32_t t = timer_hw->timerawl;
        rows(P, 8);
        P->us_draw += timer_hw->timerawl - t;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    J.in = 0;
}

// ---------------------------------------------------------------- the program's stack and the firmware's
// The firmware runs on the main stack, the program on the process stack: interrupts always take the main one
static void __attribute__((naked, noinline)) go_in(uint32_t *sp_lim) {
    __asm volatile(
        "push {r0, r4-r11, lr}\n vpush {s16-s31}\n"
        "ldr r1, [r0]\n ldr r2, [r0, #4]\n"
        "msr psplim, r2\n msr psp, r1\n"
        "mrs r3, control\n orr r3, r3, #2\n msr control, r3\n isb\n"
        "vpop {s16-s31}\n pop {r0, r4-r11, pc}\n");
}
static void __attribute__((naked, noinline)) go_out(uint32_t *sp_lim) {
    __asm volatile(
        "push {r0, r4-r11, lr}\n vpush {s16-s31}\n"
        "mov r1, sp\n str r1, [r0]\n"
        "mrs r3, control\n bic r3, r3, #2\n msr control, r3\n isb\n"
        "vpop {s16-s31}\n pop {r0, r4-r11, pc}\n");
}
static void h_pause(void) { go_out(&P->sp); }
static void h_idle(void) { if ((int32_t)(timer_hw->timerawl - turn_end) >= 0) h_pause(); }
static void first(void) {
    H->entry(&P->host);
    P->ended = 1;
    for (;;) h_pause();
}

// ---------------------------------------------------------------- what the program may call
static void h_print(const char *s, int n) { fwrite(s, 1, (size_t)n, stdout); }
static int h_key(void) { prog_t *p = P; if (p->k_in == p->k_out) return -1; return p->keys[p->k_out++ % 32u]; }
static int h_busy(void) { const bool b = prog_direct && (P->queued || J.go); J.idle = b; return b; }
static void flip(prog_t *s) {                // (interrupts off, or from one)
    prog_flip = 0;
    if (s->ix) {
        const uint8_t next = __atomic_exchange_n(&ix_next, 0, __ATOMIC_ACQ_REL), n = next - 1u;
        if (!next) return;
        s->ix_on = n;
        const uint8_t *const at = ix_buf(s, n);
        memcpy(ix_colours, at + 65024u, 512);
        v9990_overlay_from(s->slot, at, (const uint8_t *)ix_colours, s->w, s->h);
    } else {
        s->flips = 0;
        const uint8_t back = s->back;
        if (!s->single) s->back = !back;        // (the one that was shown is the next one's)
        if (s->at[0] < 0x10000u && !s->single) { v9990_lock(); v9990_set_reg(17, 0); v9990_set_reg(18, (v9990_get_reg(18) & 0xC0) | back); v9990_unlock(); }
        else if (s->slot < 8 && !s->single) v9990_overlay_from(s->slot, hal_card_memory() + s->at[back], hal_card_memory() + s->at[back] + 0x40000u, 128 << ((s->mode + 1) / 2), 0);
    }
    s->flip_frame = v9990_display_frame();
    v9990_touch();
}
// From the scan-out's interrupt as HDMI's next picture begins: no picture is half one and half the other, and no moment for it is missed
static volatile uint8_t held;                   // (the main loop is at the overlay)
void prog_flip_now(void) { if (prog_on && !held && P->at[0] >= 0x10000u) flip(P); }
void prog_hold(bool on) { held = on; __dmb(); }
// The picture is copied for core 1 and shown when it is made: first the last one has to be on screen (work, below)
static void h_frame(const uint8_t *px, int w, int h, const uint16_t *colours) {
    prog_t *p = P;
    p->frames++;
    if (w < 8 || h < 1 || (uint32_t)w * (uint32_t)h > QUEUE_MAX || (p->ix && (w & 3 || h > 255))) return;
    if (!p->mode) { p->px = px; p->w = w; p->h = h; return; }
    while (p->queued || J.go) { J.idle = 1; h_pause(); }
    J.idle = 0;
    if (!prog_direct) memcpy(hal_card_memory() + QUEUE_AT, px, (size_t)w * (size_t)h);
    memcpy(PAL_AT(H), colours, 512);
    p->px = prog_direct ? px : hal_card_cached(QUEUE_AT, (uint32_t)w * (uint32_t)h); p->w = w; p->h = h;
    __dsb();
    p->queued = 1;
}
static void work(prog_t *p) {
    if (J.go) return;
    // (HDMI does it as its next picture begins; the V9990's own drawings at once, the page is taken between two pictures there; and nothing waits for long where there is no HDMI)
    if (prog_flip && (p->at[0] < 0x10000u || p->single || p->slot > 7 || timer_hw->timerawl - p->flip_us > 45000u)) { const uint32_t i = save_and_disable_interrupts(); if (prog_flip) flip(p); restore_interrupts(i); }
    if (!p->queued || !p->mode) return;
    if (p->ix) {
        const uint32_t i = save_and_disable_interrupts();
        const uint8_t on = p->ix_on, next = ix_next;
        restore_interrupts(i);
        uint8_t n = 0; while (n == on || n + 1u == next) n++;
        p->ix_at = n;
        memcpy(ix_buf(p, n) + 65024u, PAL_AT(H), 512);
    } else if (p->flips || !(p->single || p->at[0] >= 0x10000u || v9990_display_frame() != p->flip_frame || timer_hw->timerawl - p->flip_us > 40000u)) return;
    J.next = J.done = 0; p->flips = 1; p->j0 = timer_hw->timerawl;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    J.go = 1; p->queued = 0;
}
static void h_sound(int k, const uint8_t *pcm, uint32_t n, uint32_t rate, int l, int r) {
    if (k < 0 || k > 7) return;
    volatile chan_t *const c = &P->ch[k];
    if (pcm != c->p || !n) { c->n = 0; __dmb(); }
    if (n) {
        c->l = l; c->r = r;
        if (c->n != n) { c->p = pcm; c->at = 0; c->step = (uint32_t)(((uint64_t)rate << 14) / 48000u); __dmb(); c->n = n; }
        prog_snd = 1;
    }
}
static int h_sound_on(int k) { return k >= 0 && k < 8 && P->ch[k].n; }
static int32_t gain = 16;                    // how loud it is, 16: as the chip
static int wave_rom(void) { const uint8_t *const r = opl4_mem(0x1200); return r && !memcmp(r, "CopyrightYAMAHA", 15); }
static int h_opl(uint32_t at, int reg, int v) {
    prog_t *p = P;
    if (reg == -2) return wave_rom();
    if (reg == -3) { gain = v; return 1; }
    if (reg == -4) { fx_wet = v < 0 ? 0 : v > 16 ? 16 : v; return 1; }
    if (reg < 0) { p->quiet = 1; prog_snd = 1; return 1; }
    if (p->quiet || p->oq_in - p->oq_out >= OPLQ) return 0;
    if (!opl4_on && !p->had_opl) p->had_opl = 1;
    p->oq[p->oq_in % OPLQ].t = at; p->oq[p->oq_in % OPLQ].w = (uint32_t)(reg & 0x3FF) << 8 | (uint8_t)v;
    __dmb();
    p->oq_in++; prog_snd = 1;
    return 1;
}
static const char *h_args(void) { return P->args; }
static void h_save(uint32_t at, const void *q, uint32_t n) { if (at + n <= CARD_SAVE_MAX) hal_prog_write(CARD_SAVE_AT - 0x10000000u + at, q, n); }

// ---------------------------------------------------------------- started and stopped
int prog_open(const char *args) {
    const card_prog_t *const h = H;
    struct { int slot, mode, ow, oh; uint32_t at[2]; uint8_t *lo[2], *hi[2], single, back, ix, ix_on; } was = { 0 };
    const bool again = prog_on;
    if (again) { was.slot = P->slot; was.mode = P->mode; was.ow = P->ow; was.oh = P->oh; was.single = P->single; was.back = P->back; was.ix = P->ix; was.ix_on = P->ix_on; for (int i = 0; i < 2; i++) { was.at[i] = P->at[i]; was.lo[i] = P->lo[i]; was.hi[i] = P->hi[i]; } }
    prog_close();
    if (hal_card_memory_size() < 0x800000u || h->magic != CARD_PROG_MAGIC || h->abi != CARD_PROG_ABI) return 0;
    if (h->fast_lo < (((uint32_t)__engine_film + 7u) & ~7u) || h->stack_top > CARD_FAST_END || h->place_n + 512u > place_size(false)) return 0;
    film_close(); pict_close();
    prog_t *p = P;
    memset(p, 0, sizeof *p);
    p->host = (card_host_t){ CARD_PROG_ABI, &timer_hw->timerawl, &turn_end, (const uint8_t *)CARD_DATA_AT, CARD_DATA_MAX, h_print, h_idle, h_pause,
        h_key, h_frame, h_busy, h_sound, h_sound_on, h_opl, h_args, h_save };
    snprintf(p->args, sizeof p->args, "%s", args ? args : "");
    p->slot = 255; p->w = 320; p->h = 200;
    if (again) { p->slot = was.slot; p->mode = was.mode; p->ow = was.ow; p->oh = was.oh; p->single = was.single; p->back = was.back; p->ix = was.ix; p->ix_on = was.ix_on; for (int i = 0; i < 2; i++) { p->at[i] = was.at[i]; p->lo[i] = was.lo[i]; p->hi[i] = was.hi[i]; } }
    gain = 16; fx_wet = 0; memset(hal_card_private(FX_AT), 0, sizeof(fx_t)); p->state = PROG_START; p->t0 = timer_hw->timerawl;
    prog_on = 1;
    return 1;
}
static void black(prog_t *p) {
    memset(ix_colours, 0, sizeof ix_colours);
    if (p->mode) for (int i = 0; i < 2 - p->single; i++) { const uint32_t n = (128u << ((p->mode + 1) / 2)) * (uint32_t)p->oh; for (uint32_t k = 0; k < n; k += 4) { *(volatile uint32_t *)(void *)(p->lo[i] + k) = 0; *(volatile uint32_t *)(void *)(p->hi[i] + k) = 0; } }
    v9990_touch();
}
static void still(void) { J.go = 0; __atomic_thread_fence(__ATOMIC_SEQ_CST); while (J.in) { } P->queued = P->flips = 0; prog_flip = 0; ix_next = 0; J.idle = 0; }
static void quiet(void) {
    for (int i = 0; i < 8; i++) P->ch[i].n = 0;
    if (prog_snd) {
        P->quiet = 1;
        const uint32_t t = timer_hw->timerawl;
        while (prog_snd && timer_hw->timerawl - t < 20000u) { }    // (core 1 does it, and stops)
        prog_snd = 0;
    }
    if (!opl4_held()) return;
    opl4_give_back();
    if (P->had_opl) opl4_on = false;        // (the chip was no one's before)
}
void prog_close(void) {
    if (!prog_on) return;
    quiet();
    still();
    black(P);
    if (P->mode && P->at[0] < 0x10000u && !P->single) { v9990_lock(); v9990_set_reg(17, 0); v9990_set_reg(18, v9990_get_reg(18) & 0xC0); v9990_unlock(); }
    prog_on = 0;
    if (engine_now) { memcpy(__engine_film, __engine_film_at, (size_t)(__engine_film_end - __engine_film)); __dsb(); __isb(); }
    hal_card_private_end();
}
void prog_engine_gone(void) { prog_close(); }
// Its fault: noted, and its stack begins again with this
static void __attribute__((noreturn, used)) died(void) {
    __asm volatile("msr basepri, %0\n isb" : : "r"(0u));
    P->wrong = 1; P->ended = 1;
    for (;;) h_pause();
}
void prog_died(uint32_t *f, uint32_t back, uint32_t msp) {
    prog_t *const p = P;
    const uint32_t why = *(volatile uint32_t *)0xE000ED28u;
    const bool whole = !(why & 0x00101010u) && (uint32_t)f >= H->stack_lo && (uint32_t)f + 32u <= H->stack_top;   // (its stack was over: nothing was kept)
    p->f_why = why; p->f_at = *(volatile uint32_t *)0xE000ED38u; p->f_pc = whole ? f[6] : 0; p->f_lr = whole ? f[5] : 0;
    uint32_t *const n = (uint32_t *)(H->stack_top - 64u);
    memset(n, 0, 32);
    n[6] = (uint32_t)died & ~1u; n[7] = 0x01000000u;
    *(volatile uint32_t *)0xE000ED28u = why; *(volatile uint32_t *)0xE000ED2Cu = 0xFFFFFFFFu;    // (cleared by ones)
    *(volatile uint32_t *)0xE000EF34u &= ~1u;                                                    // (no FP registers left to put away)
    __asm volatile("msr psplim, %0\n msr psp, %1\n mov sp, %3\n dsb\n isb\n bx %2\n" : : "r"(H->stack_lo), "r"(n), "r"(back | 0x10u), "r"(msp));
    __builtin_unreachable();
}
static bool start(prog_t *p) {
    const card_prog_t *const h = H;
    uint8_t *at; uint32_t n;
    if (engine_now != ENGINE_SYMBOS) { engine_ask(ENGINE_SYMBOS); if (timer_hw->timerawl - p->t0 > 2000000u) p->state = PROG_FAULT; return false; }
    if (!place_lend(&at, &n, false) || (uint32_t)at != CARD_PLACE_AT) return false;
    memset(at, 0, h->place_n);
    memset((void *)h->fast_lo, 0, CARD_FAST_END - h->fast_lo);
    for (int i = 0; i < 2; i++) if (h->clear[i].n) memset((void *)h->clear[i].to, 0, h->clear[i].n);
    for (int i = 0; i < 3; i++) if (h->copy[i].n) memcpy((void *)h->copy[i].to, (const void *)h->copy[i].from, h->copy[i].n);
    __dsb(); __isb();
    uint32_t *sp = (uint32_t *)h->stack_top - 26;                   // s16-s31, r0, r4-r11, lr
    for (int i = 0; i < 26; i++) sp[i] = 0;
    sp[25] = (uint32_t)first | 1u;
    p->sp = (uint32_t)sp; p->lim = h->stack_lo;
    for (uint32_t *q = (uint32_t *)h->stack_lo; q < sp; q++) *q = 0xC5C5C5C5u;
    p->have = 1; p->state = PROG_RUN;
    return true;
}
uint32_t prog_task(uint32_t us) {
    prog_t *p = P;
    if (p->state == PROG_START && !start(p)) return 0;
    if (p->state != PROG_RUN) return 0;
    if (p->lost) {                              // its SRAM back, as it was
        uint8_t *at; uint32_t n;
        if (!place_lend(&at, &n, false)) return 0;
        memcpy(at, hal_card_private(KEEP_AT), H->place_n + 512u);
        p->have = 1;
        const uint8_t drawing = p->lost & 2;
        p->lost = 0;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (drawing) J.go = 1;
    }
    work(p);
    const uint32_t t = timer_hw->timerawl;
    if (J.idle && J.go) { do rows(p, 2); while (J.go && J.next < j_rows(p) && timer_hw->timerawl - t < us); return timer_hw->timerawl - t; }
    turn_end = t + us;
    go_in(&p->sp);
    const uint32_t d = timer_hw->timerawl - t;
    p->us_run += d; p->turns++;
    if (d > p->us_max) p->us_max = d;
    if (p->ended) { p->state = p->wrong ? PROG_FAULT : PROG_ENDED; quiet(); still(); black(p); }
    return d;
}

// ---------------------------------------------------------------- the commands
bool prog_show(int slot, int mode, int w, int h, const uint32_t at[2], uint8_t *const lo[2], uint8_t *const hi[2]) {
    static const uint16_t line[7] = { 0, 256, 256, 512, 512, 1024, 1024 };
    if (!prog_on || mode < 1 || mode > 6 || (mode & 1) || w < 8 || h < 1 || w > line[mode] || h > 1024) return false;
    const uint32_t size = (uint32_t)line[mode] * (uint32_t)h, a = at[0], b = at[1];
    const bool vram = a < 0x10000u && !(a & 255) && mode == 2 && a + size <= 0x10000u && (b == a || b == a + 0x10000u);
    if (!vram && ((a | b) & 3 || a < 0x80000u || b < 0x80000u || a + 0x40000u + size > FX_AT || b + 0x40000u + size > FX_AT)) return false;
    prog_t *p = P;
    J.go = 0; __atomic_thread_fence(__ATOMIC_SEQ_CST); while (J.in) { }
    p->flips = p->queued = 0; prog_flip = 0; ix_next = 0;
    const uint8_t was = p->ix; const uint32_t was_at = p->at[0];
    p->slot = slot; p->mode = mode; p->ow = w & ~3; p->oh = h; p->at[0] = a; p->at[1] = b;
    p->single = a == b; p->back = p->single ? 0 : 1;
    for (int i = 0; i < 2; i++) { p->lo[i] = lo[i]; p->hi[i] = hi[i]; }
    p->ix = !vram && !p->single && slot < 8 && mode >= 4 && h >= 200;
    if (p->ix && !(was && was_at == a)) { memset(ix_colours, 0, sizeof ix_colours); p->ix_on = 0; }
    if (!p->ix && was) black(p);                // (what is there is of the other kind)
    return true;
}
uint32_t prog_page(int slot, uint32_t a) {
    const prog_t *p = P;
    if (!prog_on || p->slot != slot || p->single) return a;
    const uint32_t size = (128u << ((p->mode + 1) / 2)) * (uint32_t)p->oh, back = p->at[p->back], front = p->at[!p->back];
    return a >= back && a < back + size ? a - back + front : a;
}
// Is this slot's picture to be shown as colour numbers? Then where from, for v9990_overlay
bool prog_numbers(int slot, const uint8_t **px, const uint8_t **colours, int *w, int *h) {
    const prog_t *p = P;
    if (!prog_on || p->slot != slot || !p->ix) return false;
    *px = ix_buf(p, p->ix_on); *colours = (const uint8_t *)ix_colours; *w = p->w; *h = p->h;
    return true;
}
void prog_key(int code, bool down) {
    prog_t *p = P;
    if (prog_on && (uint8_t)(p->k_in - p->k_out) < 32u) { p->keys[p->k_in % 32u] = (uint16_t)((code & 255) | (down ? 256 : 0)); p->k_in++; }
}
void prog_status(uint8_t o[12]) {
    memset(o, 0, 12);
    const bool there = H->magic == CARD_PROG_MAGIC && H->abi == CARD_PROG_ABI;
    const uint32_t d = *(const uint32_t *)CARD_DATA_AT;
    o[0] = !prog_on ? PROG_NONE : P->state; o[1] = (uint8_t)(there | (d != 0xFFFFFFFFu && d) << 1);
    if (prog_on) { const uint32_t f = P->frames, ms = (timer_hw->timerawl - P->t0) / 1000u; for (int i = 0; i < 4; i++) { o[2 + i] = (uint8_t)(f >> 8 * i); o[6 + i] = (uint8_t)(ms >> 8 * i); } }
}
// A program or its data into the flash, 4 KB at a time. Its first 4 KB are written last: one that is not whole does not count
#define PUT_AT   QUEUE_AT                   // (no program runs meanwhile)
#define FIRST_AT (QUEUE_AT + 4096u)
static struct { uint32_t to, size, got; bool on, bad, gone; } put;
static bool put_block(uint32_t to, const uint8_t *p) {
    if (!memcmp((const void *)(0x14000000u + to), p, 4096u)) return true;       // (past the cache; there already)
    hal_prog_write(to, p, 4096u);
    return !memcmp((const void *)(0x14000000u + to), p, 4096u);
}
bool prog_store(int what, const uint8_t *q, uint32_t n) {
    if (hal_card_memory_size() < 0x800000u) return false;
    uint8_t *const buf = hal_card_memory() + PUT_AT, *const first = hal_card_memory() + FIRST_AT;
    if (what == 0 || what == 1) {
        const uint32_t size = q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
        put.on = false;
        if (n != 4 || size < 16u || size > (what ? CARD_DATA_MAX : CARD_SAVE_AT - CARD_PROG_AT)) return false;
        prog_close(); film_close(); pict_close();
        put.to = (what ? CARD_DATA_AT : CARD_PROG_AT) - 0x10000000u; put.size = size; put.got = 0; put.bad = put.gone = false; put.on = true;
        return true;
    }
    if (!put.on || prog_on) return false;
    if (what == 2) {
        while (n) {
            const uint32_t o = put.got % 4096u, m = n < 4096u - o ? n : 4096u - o;
            if (put.got + m > put.size) { put.bad = true; return false; }
            memcpy(buf + o, q, m); q += m; n -= m; put.got += m;
            if (put.got % 4096u && put.got != put.size) continue;
            if (put.got % 4096u) memset(buf + put.got % 4096u, 0xFF, 4096u - put.got % 4096u);
            const uint32_t b = (put.got - 1u) / 4096u;
            if (!b) { memcpy(first, buf, 4096u); continue; }
            if (!put.gone && memcmp((const void *)(0x14000000u + put.to + b * 4096u), buf, 4096u)) {    // (the first that is new: the old one goes)
                uint8_t *const none = first + 4096u;
                memset(none, 0, 4096u); put.bad |= !put_block(put.to, none); put.gone = true;
            }
            put.bad |= !put_block(put.to + b * 4096u, buf);
        }
        return !put.bad;
    }
    put.on = false;
    return what == 3 && !put.bad && put.got == put.size && put_block(put.to, first);
}
void prog_stats(char *out, int n) {
    if (!prog_on) { snprintf(out, (size_t)n, "no program running; in the flash: %s\n", H->magic == CARD_PROG_MAGIC ? H->name : "none"); return; }
    prog_t *p = P;
    uint32_t free_ = 0; for (const uint32_t *q = (const uint32_t *)H->stack_lo; q < (const uint32_t *)H->stack_top && *q == 0xC5C5C5C5u; q++) free_ += 4;
    const uint32_t us = timer_hw->timerawl - p->t0, f = p->frames ? p->frames : 1;
    snprintf(out, (size_t)n, "%s: state %u, %lu pictures in %lu ms (%lu us each: %lu its own, %lu copied by core 1, in %lu); %lu turns, the longest %lu us; stack %lu free; SRAM taken away %lu times\n",
             H->name, p->state, (unsigned long)p->frames, (unsigned long)(us / 1000u), (unsigned long)(us / f), (unsigned long)(p->us_run / f), (unsigned long)(p->us_draw / f), (unsigned long)(p->us_wall / f),
             (unsigned long)p->turns, (unsigned long)p->us_max, (unsigned long)free_, (unsigned long)p->moved);
    if (p->wrong) { const size_t k = strlen(out); snprintf(out + k, (size_t)n - k, "It went wrong at %08lX (from %08lX), cfsr %08lX, address %08lX\n", (unsigned long)p->f_pc, (unsigned long)p->f_lr, (unsigned long)p->f_why, (unsigned long)p->f_at); }
    p->frames = p->us_run = p->us_max = p->turns = p->us_draw = p->us_wall = 0; p->t0 = timer_hw->timerawl;
}
void prog_dump(void (*put)(const uint8_t *p, uint32_t n)) {
    prog_t *p = P;
    if (!prog_on || !p->px || !p->have) return;
    put(p->px, (uint32_t)p->w * (uint32_t)p->h);
}

// ---------------------------------------------------------------- core 1: 8 of HDMI's samples (while prog_snd)
void prog_sound(int32_t out[8][2]) {
    prog_t *p = P;
    const uint32_t now = timer_hw->timerawl;
    if (p->quiet) {
        PLACE_OPL4_IN();
        if (opl4_held() && !place_out.opl4) { for (int b = 0; b < 2; b++) for (int i = 0; i < 9; i++) opl4_fm_write((unsigned)(b << 8 | 0xB0 | i), 0); for (int i = 0; i < 24; i++) opl4_pcm_write((unsigned)(0x68 + i), 0x40); }
        PLACE_OPL4_OUT();
        p->oq_out = p->oq_in; __dmb(); p->quiet = 0;
        bool any = false; for (int i = 0; i < 8; i++) any |= p->ch[i].n != 0;
        if (!any) { prog_snd = 0; return; }
    }
    if (p->oq_in != p->oq_out) {
        PLACE_OPL4_IN();
        opl4_on = true;
        opl4_hold(hal_card_private(OPL_AT));    // (the CPC's sounds are not spoiled: SymbOS sets its channels up once)
        for (int k = 0; k < 40 && p->oq_in != p->oq_out; k++) {
            const uint32_t i = p->oq_out % OPLQ;
            if ((int32_t)(p->oq[i].t - now) > 0) break;
            if (!place_out.opl4) { const uint32_t w = p->oq[i].w; if (w >> 17) opl4_pcm_write(w >> 8 & 0xFF, (uint8_t)w); else opl4_fm_write(w >> 8 & 0x1FF, (uint8_t)w); }
            __dmb(); p->oq_out++;
        }
        PLACE_OPL4_OUT();
    }
    const int32_t g = gain;
    if (g != 16) for (int k = 0; k < 8; k++) { out[k][0] = out[k][0] * g / 16; out[k][1] = out[k][1] * g / 16; }
    if (fx_wet) prog_fx(hal_card_private(FX_AT), out, fx_wet);
    for (int i = 0; i < 8; i++) {
        volatile chan_t *const c = &p->ch[i];
        const uint32_t n = c->n;
        if (!n) continue;
        const uint8_t *const d = c->p; uint32_t at = c->at; const uint32_t step = c->step; const int32_t l = c->l * sound_gain[VOL_PCM] >> 7, r = c->r * sound_gain[VOL_PCM] >> 7;
        for (int k = 0; k < 8; k++) {
            if (at >> 14 >= n) { c->n = 0; break; }
            const int32_t v = ((int32_t)d[at >> 14] - 128) * 64;
            out[k][0] += v * l >> 8; out[k][1] += v * r >> 8;
            at += step;
        }
        c->at = at;
    }
}
#else
// The emulator: the program is the card's own (the same file), done by a Cortex-M33 of ours (m33.c) at the card's speed. Its flash is the
// emulator's (hal_prog_flash, kept in a file), its memory is here. It can touch nothing else, and if it goes wrong it alone is ended.
#include "m33.h"
#include <stdlib.h>
static fx_t e_fx;
volatile uint8_t prog_flip;
void prog_flip_now(void) {}
void prog_hold(bool on) { (void)on; }
static uint16_t ix_colours[256];
#define OPLQ 640u
#define CPU_MHZ 384u
#define MB 0x100000u
#define SERVICES 0x100u                     // what it may call: an address each, 4 apart, in the order of card_host_t
#define OVER     0x80u                      // (where its entry returns to)
#define TIMER_AT 0x400B0028u                // TIMERAWL, and when its turn ends
#define TURN_AT  0x400FF000u
#define HOST_AT  0x20000100u                // card_host_t as it sees it, and what it was started with
#define ARGS_AT  0x20000200u
enum { S_PRINT, S_IDLE, S_PAUSE, S_KEY, S_FRAME, S_BUSY, S_SOUND, S_SOUND_ON, S_OPL, S_ARGS, S_SAVE, SERVICES_N };
typedef struct {                            // card_prog_t with the card's addresses
    uint32_t magic, abi, size; char name[20]; uint32_t entry;
    struct { uint32_t from, to, n; } copy[3];
    struct { uint32_t to, n; } clear[2];
    uint32_t place_n, fast_lo, stack_lo, stack_top;
} head_t;
_Static_assert(sizeof(head_t) == 104, "the head of a card program");
static struct {
    int state; char args[64];
    int slot, mode, ow, oh, single, back; uint32_t at[2]; uint8_t *lo[2], *hi[2];
    uint32_t frames, t0, wait, ready, turn, us; int32_t budget; uint32_t mhz; bool ix; int pw, ph; uint16_t keys[32]; uint8_t k_in, k_out;
    struct { const uint8_t *p; uint32_t n, at, step; int l, r; } ch[8];
    struct { uint32_t t, w; } oq[OPLQ]; uint32_t oq_in, oq_out;
} E;
static uint8_t *sram, *mem;                 // 1 MB and 2 MB (8 bytes more each), its own
static struct { int what; uint32_t size, got; uint8_t *p; } put;
static uint32_t now_us(void) { return (uint32_t)(hal_now_cycles() / 4); }
static uint32_t its_us(void) { return E.turn + (uint32_t)(E.budget - m33_left()) / E.mhz; }      // (within its turn)
static bool head(head_t *h) {
    const uint8_t *const f = hal_prog_flash();
    if (!f) return false;
    memcpy(h, f + (CARD_PROG_AT - 0x10000000u), sizeof *h);
    return h->magic == CARD_PROG_MAGIC && h->abi == CARD_PROG_ABI;
}
static bool have_data(void) { const uint8_t *const f = hal_prog_flash(); uint32_t d = 0; if (f) memcpy(&d, f + (CARD_DATA_AT - 0x10000000u), 4); return d && d != 0xFFFFFFFFu; }
// HDMI's lines take more than half of this processor and of the memories it reads. Measured on the card: DOOM's demo 1 in ten windows and
// desktops (scratch/doom/card_demo1_*.txt), a picture's time there against its instructions' and cache misses' time here (they go
// together, r .92 to .95); the console's memspeed tells the same (a flash read at random 424 ns with no picture, 1038 with one).
// How many times slower, in hundredths: a large picture is looked up in its colours as the lines are drawn, a small one is not
static uint32_t slower(void) {
    const int a = v9990_across();
    return E.ix ? (a == 384 ? 358u : a == 768 ? 313u : a == 1024 ? 294u : 248u) : a == 384 ? 286u : a == 768 || a == 1024 ? 253u : 240u;
}
// From a picture handed over until core 1 has copied it, and what of that the program loses (the two share the PSRAM)
static uint32_t copy_us(void) { return !E.mode ? 0 : E.ix ? 2000u : 1000u + (uint32_t)(E.ow * E.oh) * 177u / 1000u; }
static uint32_t lost_us(void) { const uint32_t n = (uint32_t)(E.ow * E.oh) * 184u / 1000u; return !E.mode ? 0 : E.ix ? 500u : n > 3280u ? n - 3280u : 0; }

static void e_frame(uint32_t px_, int w, int h, uint32_t c_) {
    const uint8_t *px; uint16_t c[256];
    E.frames++;
    if (w < 8 || h < 1 || w > 4096 || h > 4096 || (uint32_t)w * (uint32_t)h > 64000u || (E.ix && (w & 3 || h > 255))) return;
    px = m33_mem(px_, (uint32_t)w * (uint32_t)h, false);
    const uint8_t *const cp = m33_mem(c_, 512, false);
    if (!px || !cp || !E.mode) return;
    memcpy(c, cp, 512);
    if (E.ix) {                                 // (large: shown as it is, the overlay looks its colours up. One buffer is enough here)
        E.pw = w; E.ph = h;
        memcpy(E.lo[0], px, (size_t)w * (size_t)h); memcpy(ix_colours, c, 512);
        v9990_overlay_from(E.slot, E.lo[0], (const uint8_t *)ix_colours, w, h); v9990_touch();
    } else {
        const int stride = 128 << ((E.mode + 1) / 2);
        for (int y = 0; y < E.oh; y++) {
            const uint8_t *const s = px + y * h / E.oh * w, *const t = E.oh < h && y * h / E.oh + 1 < h ? s + w : s;
            uint8_t *const lo = E.lo[E.back] + y * stride, *const hi = E.hi[E.back] + y * stride;
            for (int x = 0; x < E.ow; x++) {
                const int u = x * w / E.ow; const uint32_t a = c[s[u]], b = c[t[u]], v = (a & b) + (((a ^ b) & 0x7BDEu) >> 1);
                lo[x] = (uint8_t)v; hi[x] = (uint8_t)(v >> 8);
            }
        }
        if (E.at[0] < 0x10000u && !E.single) { v9990_lock(); v9990_set_reg(17, 0); v9990_set_reg(18, (uint8_t)((v9990_get_reg(18) & 0xC0) | E.back)); v9990_unlock(); }
        else if (E.slot < 8 && !E.single) v9990_overlay_move(E.slot, hal_card_memory() + E.at[!E.back], hal_card_memory() + E.at[E.back], (uint32_t)stride * (uint32_t)E.oh);
        if (!E.single) E.back = !E.back;
        v9990_touch();
    }
    const uint32_t now = its_us(), from = (int32_t)(E.ready - now) > 0 ? E.ready : now;     // (the last one may still be being copied)
    E.ready = from + copy_us(); E.wait = from + lost_us();
    m33_pause();
}
static void e_sound(int k, uint32_t pcm_, uint32_t n, uint32_t rate, int l, int r) {
    if (k < 0 || k > 7) return;
    const uint8_t *const pcm = n ? m33_mem(pcm_, n, false) : 0;
    if (!pcm || rate > 192000u) n = 0;
    if (pcm != E.ch[k].p || n != E.ch[k].n) E.ch[k].at = 0;
    E.ch[k].p = pcm; E.ch[k].step = (uint32_t)(((uint64_t)rate << 14) / 48000u);
    E.ch[k].l = l < 0 ? 0 : l > 256 ? 256 : l; E.ch[k].r = r < 0 ? 0 : r > 256 ? 256 : r; E.ch[k].n = n; if (n) prog_snd = 1;
}
static int32_t gain = 16;                    // how loud it is, 16: as the chip
static int wave_rom(void) { const uint8_t *const r = opl4_mem(0x1200); return r && !memcmp(r, "CopyrightYAMAHA", 15); }
static int h_opl(uint32_t at, int reg, int v) {
    if (reg == -2) return wave_rom();
    if (reg == -3) { gain = v < 0 ? 0 : v > 256 ? 256 : v; return 1; }
    if (reg == -4) { fx_wet = v < 0 ? 0 : v > 16 ? 16 : v; return 1; }
    if (reg < 0) { E.oq_out = E.oq_in; if (!opl4_held()) return 1; for (int i = 0; i < 24; i++) opl4_pcm_write((unsigned)(0x68 + i), 0x40); for (int b = 0; b < 2; b++) for (int i = 0; i < 9; i++) opl4_fm_write((unsigned)(b << 8 | 0xB0 | i), 0); return 1; }
    if (E.oq_in - E.oq_out >= OPLQ) return 0;
    E.oq[E.oq_in % OPLQ].t = at; E.oq[E.oq_in % OPLQ].w = (uint32_t)(reg & 0x3FF) << 8 | (uint8_t)v; E.oq_in++; prog_snd = 1;
    return 1;
}
bool m33_io(uint32_t at, uint32_t *v) {
    if (at == TIMER_AT) *v = its_us(); else if (at == TURN_AT) *v = E.turn + E.us; else return false;
    return true;
}
// A call of the program's: its numbers in r0-r3, then on its stack
void m33_host(uint32_t at) {
    uint32_t *const r = m33.r, more[2] = { 0, 0 };
    const uint8_t *const sp = m33_mem(r[13], 8, false);
    if (sp) memcpy(more, sp, 8);
    if (at == OVER) { E.state = PROG_ENDED; m33_pause(); return; }
    switch ((at - SERVICES) / 4u) {
    case S_PRINT: { const uint32_t n = r[1]; const uint8_t *const s = n <= 65536u ? m33_mem(r[0], n, false) : 0; if (s) fwrite(s, 1, n, stdout); break; }
    case S_IDLE: if ((int32_t)(its_us() - E.turn - E.us) >= 0) m33_pause(); break;
    case S_PAUSE: E.wait = its_us() + 50u; m33_pause(); break;      // (the firmware's own round)
    case S_KEY: r[0] = E.k_in == E.k_out ? 0xFFFFFFFFu : E.keys[E.k_out++ % 32u]; break;
    case S_FRAME: e_frame(r[0], (int)r[1], (int)r[2], r[3]); break;
    case S_BUSY: r[0] = (int32_t)(E.ready - its_us()) > 0; break;
    case S_SOUND: e_sound((int)r[0], r[1], r[2], r[3], (int)more[0], (int)more[1]); break;
    case S_SOUND_ON: r[0] = r[0] < 8u && E.ch[r[0]].n; break;
    case S_OPL: r[0] = (uint32_t)h_opl(r[0], (int)r[1], (int)r[2]); break;
    case S_ARGS: r[0] = ARGS_AT; break;
    case S_SAVE: {
        const uint8_t *const p = r[2] <= CARD_SAVE_MAX ? m33_mem(r[1], r[2], false) : 0;
        if (p && r[0] <= CARD_SAVE_MAX - r[2] && !((r[0] | r[2]) & 4095u)) hal_prog_write(CARD_SAVE_AT - 0x10000000u + r[0], p, r[2]);
        break;
    }
    default: E.state = PROG_FAULT; m33_pause(); break;
    }
}
static uint8_t e_opl[OPL4_KEEP];             // the OPL4's registers as the CPC has them, while the program has the chip
static void silent(void) { for (int i = 0; i < 8; i++) E.ch[i].n = 0; h_opl(0, -1, 0); opl4_give_back(); }
void prog_close(void) {
    if (!prog_on) return;
    silent();
    prog_on = prog_snd = 0;
}
int prog_open(const char *args) {
    head_t h;
    prog_close();
    if (!head(&h) || !have_data()) return 0;
    if (h.fast_lo < 0x20068000u || h.stack_top > CARD_FAST_END || h.stack_lo < h.fast_lo || h.stack_top <= h.stack_lo || h.place_n > 0x20000u) return 0;
    film_close(); pict_close();
    memset(&E, 0, sizeof E);
    snprintf(E.args, sizeof E.args, "%s", args ? args : "");
    gain = 16; fx_wet = 0; memset(&e_fx, 0, sizeof e_fx); E.slot = 255; E.pw = 320; E.ph = 200; E.state = PROG_START; E.t0 = E.wait = E.ready = now_us(); prog_on = 1;
    return 1;
}
static bool start(void) {
    head_t h;
    uint8_t *const flash = hal_prog_flash();
    if (!head(&h)) return false;
    if (!sram) sram = malloc(MB + 8u);
    if (!mem) mem = malloc(2u * MB + 8u);
    if (!sram || !mem || !m33_code(CARD_PROG_AT, CARD_PROG_MAX, 0x20068000u, CARD_FAST_END - 0x20068000u)) return false;
    memset(sram, 0, MB + 8u); memset(mem, 0, 2u * MB + 8u);
    for (uint32_t a = CARD_DATA_AT & ~(MB - 1u); a < CARD_PROG_AT + CARD_PROG_MAX; a += MB) m33_map(a, flash + (a - 0x10000000u), false);
    m33_map(0x20000000u, sram, true);
    m33_map(0x11600000u, mem, true); m33_map(0x11700000u, mem + MB, true);
    m33_reset();
    for (int i = 0; i < 2; i++) if (h.clear[i].n) { uint8_t *const d = m33_mem(h.clear[i].to, h.clear[i].n, true); if (!d) return false; memset(d, 0, h.clear[i].n); }
    for (int i = 0; i < 3; i++) if (h.copy[i].n) {
        uint8_t *const d = m33_mem(h.copy[i].to, h.copy[i].n, true); const uint8_t *const s = m33_mem(h.copy[i].from, h.copy[i].n, false);
        if (!d || !s) return false;
        memmove(d, s, h.copy[i].n);
    }
    uint32_t w[16] = { CARD_PROG_ABI, TIMER_AT, TURN_AT, CARD_DATA_AT, CARD_DATA_MAX };
    for (uint32_t i = 0; i < SERVICES_N; i++) w[5 + i] = (SERVICES + 4u * i) | 1u;
    memcpy(sram + (HOST_AT - 0x20000000u), w, sizeof w);
    memcpy(sram + (ARGS_AT - 0x20000000u), E.args, sizeof E.args);
    m33.r[0] = HOST_AT; m33.r[13] = h.stack_top & ~7u; m33.r[14] = OVER | 1u; m33.r[15] = h.entry;
    return true;
}
uint32_t prog_task(uint32_t us) {
    if (E.state == PROG_START) {
        if (engine_now != ENGINE_SYMBOS) { engine_ask(ENGINE_SYMBOS); return 0; }
        E.state = start() ? PROG_RUN : PROG_FAULT;
    }
    if (E.state != PROG_RUN || (int32_t)(now_us() - E.wait) < 0) return 0;
    E.mhz = CPU_MHZ * 100u / slower();
    E.turn = now_us(); E.us = us; E.budget = (int32_t)(us * E.mhz);
    int32_t took = 0;
    if (m33_run(E.budget, &took) == M33_FAULT) {
        E.state = PROG_FAULT;
        printf("card program: it went wrong at %08X (from %08X), address %08X\n", (unsigned)m33.why, (unsigned)m33.r[14], (unsigned)m33.at);
    }
    if (E.state != PROG_RUN) silent();
    return (uint32_t)took / E.mhz + 1u;
}
bool prog_show(int slot, int mode, int w, int h, const uint32_t at[2], uint8_t *const lo[2], uint8_t *const hi[2]) {
    static const uint16_t line[7] = { 0, 256, 256, 512, 512, 1024, 1024 };
    if (!prog_on || mode < 1 || mode > 6 || (mode & 1) || w < 8 || h < 1 || w > line[mode] || h > 1024) return false;
    E.slot = slot; E.mode = mode; E.ow = w & ~3; E.oh = h; E.single = at[0] == at[1]; E.back = !E.single;
    for (int i = 0; i < 2; i++) { E.at[i] = at[i]; E.lo[i] = lo[i]; E.hi[i] = hi[i]; }
    E.ix = at[0] >= 0x10000u && !E.single && slot < 8 && mode >= 4 && h >= 200;
    if (E.ix) memset(ix_colours, 0, sizeof ix_colours);
    return true;
}
bool prog_numbers(int slot, const uint8_t **px, const uint8_t **colours, int *w, int *h) {
    if (!prog_on || E.slot != slot || !E.ix) return false;
    *px = E.lo[0]; *colours = (const uint8_t *)ix_colours; *w = E.pw; *h = E.ph;
    return true;
}
uint32_t prog_page(int slot, uint32_t a) {
    if (!prog_on || E.slot != slot || E.single) return a;
    const uint32_t size = (128u << ((E.mode + 1) / 2)) * (uint32_t)E.oh, back = E.at[E.back], front = E.at[!E.back];
    return a >= back && a < back + size ? a - back + front : a;
}
void prog_key(int code, bool down) { if (prog_on && (uint8_t)(E.k_in - E.k_out) < 32u) E.keys[E.k_in++ % 32u] = (uint16_t)((code & 255) | (down ? 256 : 0)); }
void prog_status(uint8_t o[12]) {
    head_t h;
    memset(o, 0, 12);
    o[0] = (uint8_t)(prog_on ? E.state : PROG_NONE); o[1] = (uint8_t)(head(&h) | have_data() << 1);
    if (prog_on) { const uint32_t ms = (now_us() - E.t0) / 1000u; for (int i = 0; i < 4; i++) { o[2 + i] = (uint8_t)(E.frames >> 8 * i); o[6 + i] = (uint8_t)(ms >> 8 * i); } }
}
bool prog_store(int what, const uint8_t *q, uint32_t n) {      // (gathered, and into the flash when all of it has come)
    if (what == 0 || what == 1) {
        free(put.p); put.p = 0;
        if (n != 4) return false;
        const uint32_t size = q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
        if (!hal_prog_flash() || size < 16u || size > (what ? CARD_DATA_MAX : CARD_SAVE_AT - CARD_PROG_AT)) return false;
        prog_close(); film_close(); pict_close();
        put.what = what; put.size = size; put.got = 0; put.p = malloc(size);
        return put.p != 0;
    }
    if (!put.p || prog_on || (what == 2 && n > put.size - put.got)) return false;
    if (what == 2) { memcpy(put.p + put.got, q, n); put.got += n; return true; }
    const bool all = what == 3 && put.got == put.size;
    if (all) hal_prog_write((put.what ? CARD_DATA_AT : CARD_PROG_AT) - 0x10000000u, put.p, put.size);
    free(put.p); put.p = 0;
    return all;
}
bool prog_draws(void) { return false; }
void prog_core1(void) {}
void prog_let_go(void) {}
void prog_engine_gone(void) { prog_close(); }
void prog_sound(int32_t out[8][2]) {
    const uint32_t now = now_us();
    for (; E.oq_in != E.oq_out; E.oq_out++) {
        const uint32_t i = E.oq_out % OPLQ;
        if ((int32_t)(E.oq[i].t - now) > 0) break;
        const uint32_t w = E.oq[i].w; opl4_on = true; opl4_hold(e_opl); if (w >> 17) opl4_pcm_write(w >> 8 & 0xFF, (uint8_t)w); else opl4_fm_write(w >> 8 & 0x1FF, (uint8_t)w);
    }
    for (int k = 0; k < 8; k++) { out[k][0] = out[k][0] * gain / 16; out[k][1] = out[k][1] * gain / 16; }
    if (fx_wet) prog_fx(&e_fx, out, fx_wet);
    for (int i = 0; i < 8; i++) for (int k = 0; k < 8 && E.ch[i].n; k++) {
        if (E.ch[i].at >> 14 >= E.ch[i].n) { E.ch[i].n = 0; break; }
        const int32_t v = ((int32_t)E.ch[i].p[E.ch[i].at >> 14] - 128) * sound_gain[VOL_PCM] / 2;
        out[k][0] += v * E.ch[i].l >> 8; out[k][1] += v * E.ch[i].r >> 8; E.ch[i].at += E.ch[i].step;
    }
}
void prog_stats(char *o, int n) { snprintf(o, (size_t)n, "card program: state %d, %u pictures\n", prog_on ? E.state : 0, (unsigned)E.frames); }
void prog_dump(void (*put_)(const uint8_t *p, uint32_t n)) { (void)put_; }
#endif
