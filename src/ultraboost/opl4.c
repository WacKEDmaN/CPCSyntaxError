// opl4.c - an OPL4 in software (opl4.h)
//
// The behaviour follows the YMF278B as ymfm (Aaron Giles, BSD-3) describes it; the way it is worked out is
// this file's own, for speed on the M33:
//  - all of it at 48 kHz (the steps scaled from the chip's 49516 and 44100 Hz): nothing resampled;
//  - an operator is its sine times a gain (a multiplication is one cycle), not a sum of logarithms looked up;
//  - the envelopes move once a block of 8 samples, by what they would have moved in it, the gain going in a
//    straight line across the block.
#include "opl4.h"
#include "sound.h"
#include "scope.h"
#include <math.h>
#include <stdbool.h>
#include <string.h>

#include "engine.h"
#define FAST(name) UB_OPL4(name)                // its own part of SRAM, which can be lent while the chip is silent (engine.h)
#define N OPL4_BLOCK
#define OUT_HZ 48000.0f
#define FM_HZ  (33868800.0f / 684.0f)           // (an AdLib's or a Sound Blaster's: 49716, opl4_fm_rate)
#define PCM_HZ (33868800.0f / 768.0f)
#define ATT_MAX (0x3FFu << 16)
#define QUIET   (0x380u << 16)

enum { ATTACK, DECAY, SUSTAIN, RELEASE, REVERB, OFF };

static UB_OPL4_DATA int16_t sine[1024];                      // +-32767
static UB_OPL4_DATA uint16_t exp64[64];                      // 2^(-i/64), Q15
static UB_OPL4_DATA uint32_t dec_fm[64], att_fm[64], dec_pcm[64], att_pcm[64];   // the envelope's move a block at each rate: down (Q16), attack's share (Q16)

// ---------------------------------------------------------------- FM
typedef struct {
    uint32_t phase, step, step_vib;             // of 2^32 a turn, a sample; what an eighth of the deepest vibrato adds
    uint32_t env;                               // attenuation, Q16 (64 is 6 dB)
    int32_t gain;                               // at the last block's end (Q15 << 8)
    uint32_t sus;
    uint16_t tl;                                // total level + key scaling
    uint8_t state, wave, am, key;
    uint8_t rate[4];
} op_t;
typedef struct { int32_t fb0, fb1; uint8_t alg, fb, pan, four; } fch_t;
static UB_OPL4_DATA op_t op[36];
static UB_OPL4_DATA fch_t fch[18];
static uint8_t fr[512];                         // (fr and pr, the registers, are always there: what is written while the chip is away)
static volatile uint32_t away_n;                // how many were
static uint32_t lfo_am, lfo_pm;                 // samples
static uint32_t noise = 1;
static float fm_hz = FM_HZ;

static inline __attribute__((always_inline)) uint32_t gain_of(uint32_t a) { return a >= 0x3FF ? 0 : (uint32_t)exp64[a & 63] >> (a >> 6); }   // Q15

// a waveform's value at x (0-1023, a turn), +-32767: op_run's and the feedback's loops, one for each
#define WAVES(LOOP) switch (wave) { \
    case 0: LOOP(sine[x]) break; \
    case 1: LOOP(x & 512 ? 0 : sine[x]) break; \
    case 2: LOOP(sine[x & 511]) break; \
    case 3: LOOP(x & 256 ? 0 : sine[x & 511]) break; \
    case 4: LOOP(x & 512 ? 0 : sine[x * 2]) break; \
    case 5: LOOP(x & 512 ? 0 : sine[x * 2 & 511]) break; \
    case 6: LOOP(x & 512 ? -32767 : 32767) break; \
    default: LOOP(x & 512 ? -(int32_t)(exp64[(1023 - x) * 2 & 63] >> ((1023 - x) >> 5)) : (int32_t)(exp64[x * 2 & 63] >> (x >> 5))) break; }

// an operator for a block (+-8191): its phase moved by mod (another's output) when there is one, its gain
// going up by dg a sample; added to out, or put there
static inline __attribute__((always_inline)) uint32_t op_run(uint32_t ph, const uint32_t st, int32_t g, const int32_t dg, const unsigned wave,
                                                             const int32_t *mod, int32_t *out, const int add) {
#define PLAIN(E) for (int i = 0; i < N; i++) { const uint32_t x = (mod ? ph + ((uint32_t)mod[i] << 21) : ph) >> 22; ph += st; g += dg; \
        const int32_t o = ((E) * (g >> 8)) >> 17; if (add) out[i] += o; else out[i] = o; }
    WAVES(PLAIN)
    return ph;
}
static uint32_t FAST(run_plain)(uint32_t ph, uint32_t st, int32_t g, int32_t dg, unsigned wave, int32_t *out) { return op_run(ph, st, g, dg, wave, 0, out, 0); }
static uint32_t FAST(run_plain_add)(uint32_t ph, uint32_t st, int32_t g, int32_t dg, unsigned wave, int32_t *out) { return op_run(ph, st, g, dg, wave, 0, out, 1); }
static uint32_t FAST(run_mod)(uint32_t ph, uint32_t st, int32_t g, int32_t dg, unsigned wave, const int32_t *mod, int32_t *out) { return op_run(ph, st, g, dg, wave, mod, out, 0); }
static uint32_t FAST(run_mod_add)(uint32_t ph, uint32_t st, int32_t g, int32_t dg, unsigned wave, const int32_t *mod, int32_t *out) { return op_run(ph, st, g, dg, wave, mod, out, 1); }
static uint32_t FAST(run_fb)(uint32_t ph, uint32_t st, int32_t g, int32_t dg, unsigned wave, fch_t *c, int32_t *out) {
    int32_t a = c->fb0, b = c->fb1;             // (its own last two outputs move its phase)
    const unsigned sh = 10u - c->fb;
#define FEED(E) for (int i = 0; i < N; i++) { const uint32_t x = (ph + ((uint32_t)((a + b) >> sh) << 22)) >> 22; ph += st; g += dg; a = b; \
        b = ((E) * (g >> 8)) >> 17; out[i] = b; }
    WAVES(FEED)
    c->fb0 = a; c->fb1 = b;
    return ph;
}

// the envelope a block on -> the gain it ends at (Q15 << 8; 0: not heard)
static int32_t FAST(op_env)(op_t *o, uint32_t am) {
    if (o->state == ATTACK) {
        const uint32_t k = att_fm[o->rate[ATTACK]], d = (uint32_t)(((uint64_t)(o->env + 65536u) * k) >> 16);
        if (d >= o->env) { o->env = 0; o->state = DECAY; } else o->env -= d;
    } else {
        if (o->state == DECAY && o->env >= o->sus) o->state = SUSTAIN;   // (first: with a sustain level of 0 there is no decay)
        o->env += dec_fm[o->rate[o->state]];
        if (o->env > ATT_MAX) o->env = ATT_MAX;
        if (o->state == DECAY && o->env >= o->sus) { o->env = o->sus; o->state = SUSTAIN; }   // (a block's step can be 6 dB)
    }
    if (o->env >= QUIET) return 0;
    return (int32_t)(gain_of((o->env >> 16) + o->tl + (o->am ? am : 0u)) << 8);
}
// operator o into out (fb: its channel, when it feeds itself) -> false: silent (out all 0, or left as it was when adding)
static bool FAST(op_play)(op_t *o, uint32_t am, int32_t pm, const int32_t *mod, fch_t *fb, int32_t *out, bool add) {
    const int32_t g1 = op_env(o, am), g0 = o->gain;
    const uint32_t st = o->step + (uint32_t)((int32_t)o->step_vib * pm);
    if (!(g0 | g1)) {
        o->phase += st * N;
        if (fb) fb->fb0 = fb->fb1 = 0;
        if (!add) for (int i = 0; i < N; i++) out[i] = 0;
        return false;
    }
    o->gain = g1;
    const int32_t dg = (g1 - g0) / N;
    if (fb && fb->fb) o->phase = run_fb(o->phase, st, g0, dg, o->wave, fb, out);
    else if (mod) o->phase = add ? run_mod_add(o->phase, st, g0, dg, o->wave, mod, out) : run_mod(o->phase, st, g0, dg, o->wave, mod, out);
    else o->phase = add ? run_plain_add(o->phase, st, g0, dg, o->wave, out) : run_plain(o->phase, st, g0, dg, o->wave, out);
    return true;
}

// one operator's output at phase x (0-1023), gain g
static inline __attribute__((always_inline)) int32_t wave_at(unsigned wave, uint32_t x, int32_t g) {
    int32_t v = 0;
#define ONE(E) v = (E);
    WAVES(ONE)
    return (v * (g >> 8)) >> 17;
}
// drum mode's channels 7 and 8: hi-hat, snare, tom, cymbal (operators 13 16 14 17), whose phases come from
// each other's and from noise
static void FAST(drums)(uint32_t am, int32_t pm, int32_t *l7, int32_t *l8) {
    op_t *hh = &op[14], *sd = &op[15], *cy = &op[17];
    op_play(&op[16], am, pm, 0, 0, l8, false);
    const int32_t h1 = op_env(hh, am), s1 = op_env(sd, am), c1 = op_env(cy, am);
    int32_t gh = hh->gain, gs = sd->gain, gc = cy->gain;
    const int32_t dh = (h1 - gh) / N, ds = (s1 - gs) / N, dc = (c1 - gc) / N;
    hh->gain = h1; sd->gain = s1; cy->gain = c1;
    const uint32_t sh = hh->step + (uint32_t)((int32_t)hh->step_vib * pm), sc = cy->step + (uint32_t)((int32_t)cy->step_vib * pm);
    for (int i = 0; i < N; i++) {
        const uint32_t p = hh->phase >> 22, q = cy->phase >> 22, nb = noise & 1;
        hh->phase += sh; cy->phase += sc;
        noise = (noise >> 1) ^ (nb ? 0x800302u : 0u);
        const uint32_t sel = (((p >> 2) ^ (p >> 7)) | (p >> 3) | ((q >> 5) ^ (q >> 3))) & 1;
        gh += dh; gs += ds; gc += dc;
        l7[i] = wave_at(hh->wave, sel << 9 | (0xD0u >> (2 * (nb ^ sel))), gh) + wave_at(sd->wave, (0x100u << (p >> 8 & 1)) ^ nb << 8, gs);
        l8[i] += wave_at(cy->wave, 0x100u | sel << 9, gc);
    }
}

static uint8_t mix_l_fm, mix_r_fm, mix_l_pcm, mix_r_pcm;
static const uint16_t mix_scale[8] = { 0x7FA, 0x5A4, 0x3FD, 0x2D2, 0x1FE, 0x169, 0xFF, 0 };

void FAST(opl4_fm_block)(int32_t out[N][2]) {
    int32_t suml[N], sumr[N], a[N], b[N], o[N];
    for (int i = 0; i < N; i++) suml[i] = sumr[i] = 0;
    // tremolo: a triangle of 3.7 Hz, 1 or 4.8 dB deep; vibrato: 8 steps at 6.1 Hz, 7 or 14 cents
    lfo_am += N; if (lfo_am >= 12970u) lfo_am -= 12970u;
    lfo_pm += N; if (lfo_pm >= 7942u) lfo_pm -= 7942u;
    uint32_t am = lfo_am * 105u / 6485u; if (am > 105u) am = 210u - am;
    am = fr[0xBD] & 0x80 ? am >> 1 : am >> 3;
    static const int8_t pm_steps[8] = { 0, 4, 8, 4, 0, -4, -8, -4 };
    int32_t pm = pm_steps[lfo_pm * 8u / 7942u]; if (!(fr[0xBD] & 0x40)) pm >>= 1;
    const bool drum = fr[0xBD] & 0x20;
    for (int n = 0; n < 18; n++) {
        fch_t *c = &fch[n];
        if (drum && n >= 6 && n <= 8) {         // (drum mode's outputs are twice as loud)
            if (n == 6) {
                op_play(&op[12], am, pm, 0, c, a, false);
                op_play(&op[13], am, pm, c->alg ? 0 : a, 0, o, false);
            } else if (n == 7) { drums(am, pm, o, b); }
            else for (int i = 0; i < N; i++) o[i] = b[i];
            if (scope_live) scope_tap(SCOPE_FM + (unsigned)n, o);
            if (c->pan & 1) for (int i = 0; i < N; i++) suml[i] += 2 * o[i];
            if (c->pan & 2) for (int i = 0; i < N; i++) sumr[i] += 2 * o[i];
            continue;
        }
        if (c->four == 2) continue;             // (the other half of a four-operator one)
        op_t *o1 = &op[2 * n], *o2 = o1 + 1;
        bool heard = true;
        const bool m1 = op_play(o1, am, pm, 0, c, a, false);
        if (!c->four) {
            if (c->alg) { heard = op_play(o2, am, pm, 0, 0, a, true) || m1; for (int i = 0; heard && i < N; i++) o[i] = a[i]; }
            else heard = op_play(o2, am, pm, m1 ? a : 0, 0, o, false);
        } else {
            op_t *o3 = &op[2 * (n + 3)], *o4 = o3 + 1;
            switch (c->alg | fch[n + 3].alg << 1) {
            case 0: op_play(o2, am, pm, a, 0, b, false); op_play(o3, am, pm, b, 0, a, false); op_play(o4, am, pm, a, 0, o, false); break;
            case 1: op_play(o2, am, pm, 0, 0, b, false); op_play(o3, am, pm, b, 0, o, false); op_play(o4, am, pm, o, 0, a, true); for (int i = 0; i < N; i++) o[i] = a[i]; break;
            case 2: op_play(o2, am, pm, a, 0, o, false); op_play(o3, am, pm, 0, 0, b, false); op_play(o4, am, pm, b, 0, o, true); break;
            default: op_play(o2, am, pm, 0, 0, b, false); op_play(o3, am, pm, b, 0, a, true); op_play(o4, am, pm, 0, 0, a, true); for (int i = 0; i < N; i++) o[i] = a[i]; break;
            }
        }
        if (!heard) o[0] = o[1] = o[2] = o[3] = o[4] = o[5] = o[6] = o[7] = 0;
        if (scope_live) scope_tap(SCOPE_FM + (unsigned)n, o);
        if (!heard) continue;
        if (c->pan & 1) for (int i = 0; i < N; i++) suml[i] += o[i];
        if (c->pan & 2) for (int i = 0; i < N; i++) sumr[i] += o[i];
    }
    const int32_t v = sound_gain[VOL_FM], l = mix_scale[mix_l_fm] * v >> 7, r = mix_scale[mix_r_fm] * v >> 7;
    for (int i = 0; i < N; i++) {
        out[i][0] += (suml[i] > 32767 ? 32767 : suml[i] < -32768 ? -32768 : suml[i]) * l >> 11;
        out[i][1] += (sumr[i] > 32767 ? 32767 : sumr[i] < -32768 ? -32768 : sumr[i]) * r >> 11;
    }
}

static void fm_channel(int n);
static int op_at(unsigned reg) {                // register offset 0-21 (+&100) -> our operator (two a channel, together), or -1
    const unsigned r = reg & 0x1F;
    if (r > 21 || (r & 7) > 5) return -1;
    const unsigned ch = (r >> 3) * 3 + (r & 7) % 3 + (reg & 0x100 ? 9 : 0);
    return (int)(2 * ch + ((r & 7) > 2));
}
static void fm_op(int i) {                      // an operator's settings worked out from the registers
    op_t *o = &op[i];
    const int ch = i / 2, c9 = ch % 9, bank = ch > 8 ? 0x100 : 0;
    const int r = bank + (c9 / 3) * 8 + c9 % 3 + (i & 1) * 3;
    const int hc = ch >= 3 && fch[ch].four == 2 ? ch - 3 : ch, hr = (hc > 8 ? 0x100 : 0) + hc % 9;   // (four operators: the first half's pitch and key)
    const uint32_t f = fr[0xA0 + hr] | (fr[0xB0 + hr] & 3u) << 8, blk = fr[0xB0 + hr] >> 2 & 7u;
    static const uint8_t mul2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };
    const uint8_t v20 = fr[0x20 + r], v40 = fr[0x40 + r], v60 = fr[0x60 + r], v80 = fr[0x80 + r];
    o->step = (uint32_t)(uint64_t)((float)((f << blk) * mul2[v20 & 15]) * (2048.0f * fm_hz / OUT_HZ));
    o->step_vib = v20 & 0x40 ? (uint32_t)((float)(((f >> 7) << blk) * mul2[v20 & 15]) * (256.0f * fm_hz / OUT_HZ)) : 0;
    o->am = v20 >> 7;
    static const uint8_t ksl[16] = { 0, 24, 32, 37, 40, 43, 45, 47, 48, 50, 51, 52, 53, 54, 55, 56 };
    static const uint8_t ksl_shift[4] = { 0, 2, 1, 3 };
    int k = v40 >> 6 ? ksl[f >> 6] - 8 * (7 - (int)blk) : 0;
    o->tl = (uint16_t)((v40 & 63) * 8 + (k > 0 ? k << ksl_shift[v40 >> 6] : 0));
    uint32_t sl = v80 >> 4; sl |= (sl + 1) & 16; o->sus = sl << 21;
    const uint32_t kc = blk << 1 | (f >> (fr[0x08] & 0x40 ? 8 : 9) & 1u), ks = v20 & 0x10 ? kc : kc >> 2;
    const uint8_t raw[4] = { v60 >> 4, v60 & 15, v20 & 0x20 ? 0 : v80 & 15, v80 & 15 };
    for (int e = 0; e < 4; e++) { uint32_t q = raw[e] ? raw[e] * 4u + ks : 0; o->rate[e] = (uint8_t)(q > 63 ? 63 : q); }
    o->wave = fr[0xE0 + r] & (fr[0x105] & 1 ? 7 : 3);
    static const uint8_t drum_bit[6] = { 0x10, 0x10, 0x01, 0x08, 0x04, 0x02 };
    const uint8_t key = (fr[0xB0 + hr] >> 5 & 1) | (i >= 12 && i < 18 && fr[0xBD] & 0x20 && fr[0xBD] & drum_bit[i - 12] ? 1 : 0);
    if (key && !o->key) { o->state = ATTACK; o->phase = 0; if (o->rate[ATTACK] >= 62) o->env = 0; }
    else if (!key && o->key) o->state = RELEASE;
    o->key = key;
}
static void fm_channel(int n) {
    fch_t *c = &fch[n];
    const int r = (n > 8 ? 0x100 : 0) + n % 9, v = fr[0xC0 + r], c9 = n % 9;
    c->alg = v & 1; c->fb = v >> 1 & 7;
    c->pan = fr[0x105] & 1 ? v >> 4 & 3 : 3;
    c->four = c9 < 6 && fr[0x105] & 1 && fr[0x104] >> (c9 % 3 + (n > 8 ? 3 : 0)) & 1 ? (c9 < 3 ? 1 : 2) : 0;
    if (c->four == 2) c->pan = 0;
    fm_op(2 * n); fm_op(2 * n + 1);
    if (c->four == 1) { fch[n + 3].four = 2; fm_op(2 * n + 6); fm_op(2 * n + 7); }
}
void opl4_fm_rate(float hz) { fm_hz = hz ? hz : FM_HZ; if (place_out.opl4) { away_n++; return; } for (int n = 0; n < 18; n++) fm_channel(n); }
void opl4_fm_write(unsigned reg, uint8_t v) {
    reg &= 0x1FF;
    fr[reg] = v;
    if (place_out.opl4) { away_n++; place_opl4_want = 1; return; }
    const unsigned r = reg & 0xFF;
    if (reg == 0xBD) for (int i = 12; i < 18; i++) fm_op(i);   // (the drums' keys)
    else if (r == 0x08 || reg == 0x104 || reg == 0x105) for (int n = 0; n < 18; n++) fm_channel(n);
    else if ((r >= 0x20 && r < 0xA0) || r >= 0xE0) { const int i = op_at(reg & 0x11F); if (i >= 0) fm_op(i); }
    else if (r >= 0xA0 && r < 0xD0 && (r & 15) < 9) fm_channel((int)(r & 15) + (reg & 0x100 ? 9 : 0));
}

// ---------------------------------------------------------------- the sample channels
typedef struct {
    uint32_t pos, step;                         // Q16 samples
    const uint8_t *m;                           // its samples
    uint32_t end, loop;                         // Q16 samples
    uint32_t env, sus;
    int32_t gl, gr;                             // at the last block's end (Q15 << 8)
    uint16_t tl, panl, panr;
    uint8_t fmt, state, key, rate[5];
} pch_t;
static UB_OPL4_DATA pch_t pch[24];
static uint8_t pr[256];
// the chip's 4 MB: Yamaha's sample ROM (2 MB) when the card has been given one, then sample RAM
static const uint8_t *rom;
static uint8_t *ram;
static uint32_t ram_size;
uint8_t *opl4_mem(uint32_t a) {
    a &= 0x3FFFFFu;
    if (a < OPL4_RAM) return rom ? (uint8_t *)(uintptr_t)(rom + a) : 0;
    return a - OPL4_RAM < ram_size ? ram + (a - OPL4_RAM) : 0;
}

// a channel's next N samples (+-32767, in between two by a straight line)
static uint32_t FAST(pcm_fetch)(const pch_t *c, int32_t *s) {
    uint32_t p = c->pos;
    const uint32_t st = c->step, end = c->end, back = c->end - c->loop;
    const uint8_t *const m = c->m;
#define FETCH(S) for (int i = 0; i < N; i++) { \
        uint32_t x = p >> 16; const int32_t s0 = S; x++; if (x >= end >> 16) x -= back >> 16; const int32_t s1 = S; \
        s[i] = s0 + ((s1 - s0) * (int32_t)(p >> 1 & 0x7FFF) >> 15); \
        p += st; if (p >= end) p -= back; }
    switch (c->fmt) {
    case 0: FETCH((int32_t)(int8_t)m[x] << 8) break;
    case 2: FETCH((int32_t)(int16_t)__builtin_bswap16(((const struct { uint16_t v; } __attribute__((packed)) *)(m + 2 * x))->v)) break;
    default: FETCH((int32_t)(int16_t)(x & 1 ? m[x / 2 * 3 + 2] << 8 | (m[x / 2 * 3 + 1] & 0xF0) : m[x / 2 * 3] << 8 | (m[x / 2 * 3 + 1] << 4 & 0xF0))) break;
    }
    return p;
}
void FAST(opl4_pcm_block)(int32_t out[N][2]) {
    int32_t s[N], suml[N], sumr[N];
    for (int i = 0; i < N; i++) suml[i] = sumr[i] = 0;
    for (int n = 0; n < 24; n++) {
        pch_t *c = &pch[n];
        if (c->state == OFF) continue;
        if (c->state == ATTACK) {
            const uint32_t d = (uint32_t)(((uint64_t)(c->env + 65536u) * att_pcm[c->rate[ATTACK]]) >> 16);
            if (d >= c->env) { c->env = 0; c->state = DECAY; } else c->env -= d;
        } else {
            if (c->state == DECAY && c->env >= c->sus) c->state = SUSTAIN;   // (as the FM's)
            c->env += dec_pcm[c->rate[c->state]];
            if (c->state == DECAY && c->env >= c->sus) { c->env = c->sus; c->state = SUSTAIN; }
            if (c->env >= QUIET && c->state >= RELEASE) { c->state = OFF; c->env = ATT_MAX; c->gl = c->gr = 0; continue; }
            if (c->env > ATT_MAX) c->env = ATT_MAX;
        }
        const uint32_t a = (c->env >> 16) + c->tl;
        const int32_t gl = (int32_t)(gain_of(a + c->panl) << 8), gr = (int32_t)(gain_of(a + c->panr) << 8);
        int32_t l = c->gl, r = c->gr;
        const int32_t dl = (gl - l) / N, dr = (gr - r) / N;
        c->gl = gl; c->gr = gr;
        c->pos = pcm_fetch(c, s);
        for (int i = 0; i < N; i++) { l += dl; r += dr; suml[i] += s[i] * (l >> 8) >> 17; sumr[i] += s[i] * (r >> 8) >> 17; }
        if (scope_live) { const int32_t g = (gl > gr ? gl : gr) >> 8; for (int i = 0; i < N; i++) s[i] = s[i] * g >> 17; scope_tap(SCOPE_PCM + (unsigned)n, s); }
    }
    const int32_t v = sound_gain[VOL_WAVE], l = mix_scale[mix_l_pcm] * v >> 7, r = mix_scale[mix_r_pcm] * v >> 7;
    for (int i = 0; i < N; i++) { out[i][0] += suml[i] * l >> 11; out[i][1] += sumr[i] * r >> 11; }
}
void FAST(opl4_block)(int32_t out[N][2]) { opl4_fm_block(out); opl4_pcm_block(out); }

static void pcm_set(int n) {
    pch_t *c = &pch[n];
    const int oct = (int8_t)(pr[0x38 + n] & 0xF0) >> 4;
    const uint32_t f = pr[0x20 + n] >> 1 | (pr[0x38 + n] & 7u) << 7;
    c->step = (uint32_t)(ldexpf((float)(0x400u + f), oct + 5) * (PCM_HZ / OUT_HZ));
    c->tl = (uint16_t)((pr[0x50 + n] >> 1) * 4);
    const int pan = (int8_t)(pr[0x68 + n] << 4) >> 4;
    c->panl = (uint16_t)(pan == -8 || pan == 7 ? 0x3FF : pan > 0 ? pan * 32 : 0);
    c->panr = (uint16_t)(pan <= -7 ? 0x3FF : pan < 0 ? -pan * 32 : 0);
    uint32_t sl = pr[0xB0 + n] >> 4; sl |= (sl + 1) & 16; c->sus = sl << 21;
    const int rc = pr[0xC8 + n] >> 4, cor = rc == 15 ? 0 : (oct + rc) * 2 + (int)(f >> 9 & 1);
    const uint8_t raw[4] = { pr[0x98 + n] >> 4, pr[0x98 + n] & 15, pr[0xB0 + n] & 15, pr[0xC8 + n] & 15 };
    for (int e = 0; e < 4; e++) { int q = raw[e] == 0 ? 0 : raw[e] == 15 ? 63 : raw[e] * 4 + cor; c->rate[e] = (uint8_t)(q < 0 ? 0 : q > 63 ? 63 : q); }
    c->rate[REVERB] = 5;
    if (pr[0x68 + n] & 0x40) { c->rate[DECAY] = 48; c->rate[SUSTAIN] = c->rate[RELEASE] = 63; c->sus = 0x80u << 16; }
    const uint8_t key = pr[0x68 + n] >> 7;
    if (key && !c->key && c->m && c->end) { c->state = ATTACK; c->pos = 0; if (c->rate[ATTACK] == 63) c->env = 0; }
    else if (!key && c->key && c->state != OFF) c->state = RELEASE;
    c->key = key;
}
static const uint8_t wave_to[5] = { 0x80, 0x98, 0xB0, 0xC8, 0xE0 };   // the registers a header sets
static uint32_t wave_head(const uint8_t *q, int n) {
    const uint32_t w = q[0x08 + n] | (q[0x20 + n] & 1u) << 8, bank = q[2] >> 2 & 7u;
    return w >= 384 && bank ? 0x80000u * bank + (w - 384) * 12 : 12 * w;
}
static void wave_regs(uint8_t *q, int n) {      // (the registers alone)
    const uint32_t h = wave_head(q, n);
    const uint8_t *const d = opl4_mem(h);
    if (d && opl4_mem(h + 11)) for (int i = 0; i < 5; i++) q[wave_to[i] + n] = d[7 + i];
}
static void pcm_wave(int n) {                   // a sample chosen: its 12-byte header
    const uint32_t h = wave_head(pr, n);
    pch_t *c = &pch[n];
    const uint8_t *d = opl4_mem(h);
    c->env = ATT_MAX;
    c->m = 0;
    if (!d || !opl4_mem(h + 11)) { c->state = OFF; return; }   // (no memory there: silent)
    c->fmt = d[0] >> 6;
    c->m = opl4_mem((d[0] & 63u) << 16 | (uint32_t)d[1] << 8 | d[2]);
    c->loop = (uint32_t)(d[3] << 8 | d[4]) << 16;
    c->end = 0x10000u - (uint32_t)(d[5] << 8 | d[6]);
    c->end = (c->end > 0xFFFFu ? 0xFFFFu : c->end) << 16;
    if (c->loop >= c->end) c->loop = c->end ? c->end - 65536u : 0;
    for (int i = 0; i < 5; i++) pr[wave_to[i] + n] = d[7 + i];
}
void opl4_pcm_write(unsigned reg, uint8_t v) {
    reg &= 0xFF;
    pr[reg] = v;
    if (reg == 0xF8) { mix_l_fm = v & 7; mix_r_fm = v >> 3 & 7; }
    else if (reg == 0xF9) { mix_l_pcm = v & 7; mix_r_pcm = v >> 3 & 7; }
    else if (reg >= 0x08 && reg < 0xF8) {
        const int n = (int)(reg - 8) % 24;
        if (place_out.opl4) {
            if (reg < 0x20) wave_regs(pr, n);
            away_n++; place_opl4_want = 1;
            return;
        }
        if (reg < 0x20) pcm_wave(n);
        pcm_set(n);
    }
}

static uint8_t *volatile held;                  // the CPC's registers while a card program has the chip: FM's 512, the wave part's 256
void opl4_bus_write(unsigned what, uint8_t v) {
    uint8_t *const h = held;
    if (!h) { if (what >> 9 & 1) opl4_pcm_write(what & 0xFF, v); else opl4_fm_write(what & 0x1FF, v); return; }
    if (what >> 9 & 1) {
        const unsigned reg = what & 0xFF;
        h[512 + reg] = v;
        if (reg >= 0x08 && reg < 0x20) wave_regs(h + 512, (int)reg - 8);
    } else h[what & 0x1FF] = v;
    away_n++;
}
static void chip_silent(void) {
    memset(op, 0, sizeof op); memset(fch, 0, sizeof fch); memset(pch, 0, sizeof pch);
    for (int i = 0; i < 36; i++) { op[i].env = ATT_MAX; op[i].state = RELEASE; }
    for (int i = 0; i < 24; i++) { pch[i].env = ATT_MAX; pch[i].state = OFF; }
}
void opl4_reset(void) {
    held = 0;
    memset(fr, 0, sizeof fr); memset(pr, 0, sizeof pr);
    pr[0xF8] = 0x1B;
    fm_hz = FM_HZ;
    mix_l_fm = mix_r_fm = 3; mix_l_pcm = mix_r_pcm = 0;   // (as the chip starts: F8 &1B, F9 &00)
    if (place_out.opl4) { away_n++; return; }
    chip_silent();
    for (int i = 0; i < 18; i++) fm_channel(i);
}
uint8_t opl4_pcm_read(unsigned reg) { const uint8_t *const h = held; return h ? h[512 + (reg & 0xFF)] : pr[reg & 0xFF]; }
static void tables(void) {
    for (int i = 0; i < 1024; i++) sine[i] = (int16_t)(32767.0f * sinf(((float)i + 0.5f) * 6.2831853f / 1024.0f));
    for (int i = 0; i < 64; i++) exp64[i] = (uint16_t)(32767.0f * exp2f((float)-i / 64.0f));
    for (int r = 0; r < 64; r++) {              // the chip's steps a sample at rate r: (4 + r's low bits) / 8 x 2^(r / 4 - 11), on average
        const float inc = r < 2 ? 0 : r >= 60 ? 8.0f : ldexpf((float)(4 + (r & 3)) / 8.0f, (r >> 2) - 11);
        const float nf = N * FM_HZ / OUT_HZ, np = N * PCM_HZ / OUT_HZ;
        dec_fm[r] = (uint32_t)(inc * nf * 65536.0f); dec_pcm[r] = (uint32_t)(inc * np * 65536.0f);
        const float left = inc < 16 ? 1.0f - inc / 16.0f : 0;
        att_fm[r] = (uint32_t)(65536.0f * (1.0f - powf(left, nf))); att_pcm[r] = (uint32_t)(65536.0f * (1.0f - powf(left, np)));
    }
}
void opl4_init(const uint8_t *wave_rom, uint8_t *wave_ram, uint32_t wave_ram_size) {
    rom = wave_rom; ram = wave_ram; ram_size = wave_ram_size;
    tables();
    opl4_reset();
}
// Its place given back (engine.c, core 0; the code is there, the data not): the chip as the registers now say. Core 1 may go
// on writing them meanwhile (fr and pr alone, counted): then once more
void opl4_back(void) {
    tables();
    for (;;) {
        const uint32_t was = away_n;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        chip_silent();
        for (int i = 0; i < 18; i++) fm_channel(i);
        for (int n = 0; n < 24; n++) {
            uint8_t keep[5];
            for (int i = 0; i < 5; i++) keep[i] = pr[wave_to[i] + n];
            pcm_wave(n);                        // (also where no key is down: one may come without a new sample)
            for (int i = 0; i < 5; i++) pr[wave_to[i] + n] = keep[i];
            pcm_set(n);
        }
        place_opl4_away(false);
        if (away_n == was) return;
        place_opl4_away(true);
    }
}
bool opl4_held(void) { return held != 0; }
void opl4_hold(uint8_t *at) {
    if (held) return;
    memcpy(at, fr, sizeof fr); memcpy(at + 512, pr, sizeof pr);
    opl4_reset();
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    held = at;
}
void opl4_give_back(void) {
    uint8_t *const h = held;
    if (!h) return;
    const bool lent = place_out.opl4;
    if (!lent) place_opl4_away(true);           // (core 1 is not in it, and writes registers only)
    uint32_t was;
    do {
        was = away_n;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        memcpy(fr, h, sizeof fr); memcpy(pr, h + 512, sizeof pr);
        for (int i = 0; i < 9; i++) { fr[0xB0 + i] &= 0xDF; fr[0x1B0 + i] &= 0xDF; }
        fr[0xBD] &= 0xE0;
        for (int i = 0; i < 24; i++) pr[0x68 + i] &= 0x7F;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    } while (away_n != was);
    held = 0;
    mix_l_fm = pr[0xF8] & 7; mix_r_fm = pr[0xF8] >> 3 & 7; mix_l_pcm = pr[0xF9] & 7; mix_r_pcm = pr[0xF9] >> 3 & 7;
    if (lent) away_n++; else opl4_back();
}
