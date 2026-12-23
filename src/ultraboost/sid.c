// sid.c - a SID made in software (sid.h), a 48 kHz sample at a time, on core 1 with the AY chips (sound.c)
#include "sid.h"
#include <string.h>

#if defined(UB_DEVICE) && UB_DEVICE
#include "pico.h"
#define SID_FAST(name) __not_in_flash_func(name)   // (SRAM: core 1 makes the sound, the flash cache is core 0's)
#define SID_DATA __not_in_flash("sid")
#else
#define SID_FAST(name) name
#define SID_DATA
#endif

#define SID_HZ 1000000u                         // Speak&SID's clock; a C64 tune's (sidtune.c) is the PAL C64's, 985248 Hz
static uint32_t cps = (uint32_t)(((uint64_t)SID_HZ << 16) / 48000u);   // its cycles a sample, Q16 (20.8)
void sid_clock(uint32_t hz) { cps = (uint32_t)(((uint64_t)hz << 16) / 48000u); }

typedef struct {
    uint32_t acc;                               // the oscillator, 24 bits
    uint32_t lfsr;                              // the noise's shift register, 23 bits
    uint16_t freq, pw;                          // pw 12 bits
    uint16_t rate_cnt, noise;                   // cycles towards the envelope's next step; the noise's 12-bit output
    uint8_t ctrl, ad, sr;
    uint8_t env, state, exp_cnt;                // state 0 attack, 1 decay and sustain, 2 release
    uint8_t msb_rose;                           // its top bit went up this sample (the next voice's hard sync)
} voice_t;

static voice_t v[3];
uint8_t sid_reg[SID_REGS];
static uint32_t frac;
static int32_t lp, bp, f_q16 = 4000, d_q10 = 1448;
static uint8_t on;                              // written since the reset (until then nothing is worked out)

// cycles a step of the envelope for each rate (the chip's own table: attack 2 ms ... 8 s for all 255)
static const uint16_t SID_DATA rate[16] = { 9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251 };
// decay and release go slower as the level falls (the chip's exponential counter)
static inline uint8_t exp_period(uint8_t e) { return e >= 0x5D ? 1 : e >= 0x36 ? 2 : e >= 0x1A ? 4 : e >= 0x0E ? 8 : e >= 0x06 ? 16 : 30; }

void sid_reset(void) {
    memset(v, 0, sizeof v);
    for (int i = 0; i < 3; i++) { v[i].lfsr = 0x7FFFF8u; v[i].state = 2; }
    memset(sid_reg, 0, sizeof sid_reg);
    frac = 0; lp = bp = 0; f_q16 = 4000; d_q10 = 1448; on = 0;
    sid_clock(SID_HZ);
}

static void filter_set(void) {
    // the 8580's cutoff: about 30 Hz + 5.8 Hz a step of the 11-bit value (to 12 kHz). The filter runs twice
    // a sample (96 kHz) so that its top stays stable: f = 2 pi fc / 96000, Q16
    const uint32_t fc = (uint32_t)sid_reg[22] << 3 | (sid_reg[21] & 7u);
    const uint32_t hz = 30u + fc * 58u / 10u;
    f_q16 = (int32_t)(hz * 4289u / 1000u);
    d_q10 = 1448 - (int32_t)(sid_reg[23] >> 4) * 90;   // damping 1/Q: 1.41 (none) down to 0.1 (all of it)
}

void sid_write(unsigned reg, uint8_t val) {
    if (reg >= SID_REGS) return;
    const uint8_t old = sid_reg[reg];
    sid_reg[reg] = val;
    on = 1;
    if (reg < 21) {
        voice_t *x = &v[reg / 7];
        switch (reg % 7) {
        case 0: x->freq = (uint16_t)((x->freq & 0xFF00u) | val); break;
        case 1: x->freq = (uint16_t)((x->freq & 0x00FFu) | (unsigned)val << 8); break;
        case 2: x->pw = (uint16_t)((x->pw & 0x0F00u) | val); break;
        case 3: x->pw = (uint16_t)((x->pw & 0x00FFu) | (unsigned)(val & 15) << 8); break;
        case 4:
            if ((val & 1) && !(old & 1)) x->state = 0;            // gate on: attack
            else if (!(val & 1) && (old & 1)) x->state = 2;       // off: release
            if (val & 8) { x->acc = 0; x->lfsr = 0x7FFFF8u; }     // test: the oscillator held at 0
            x->ctrl = val;
            break;
        case 5: x->ad = val; break;
        default: x->sr = val; break;
        }
    } else if (reg <= 23) filter_set();
}

static inline void noise_clock(voice_t *x) {
    const uint32_t l = x->lfsr, bit = ((l >> 22) ^ (l >> 17)) & 1u;
    x->lfsr = (l << 1 | bit) & 0x7FFFFFu;
}
static inline uint16_t noise_out(uint32_t l) {   // the eight bits the chip takes from it, as the top of 12
    return (uint16_t)(((l >> 20) & 1u) << 11 | ((l >> 18) & 1u) << 10 | ((l >> 14) & 1u) << 9 | ((l >> 11) & 1u) << 8 |
                      ((l >> 9) & 1u) << 7 | ((l >> 5) & 1u) << 6 | ((l >> 2) & 1u) << 5 | (l & 1u) << 4);
}

int32_t SID_FAST(sid_sample)(void) {
    if (!on) return 0;
    frac += cps;
    const uint32_t n = frac >> 16;
    frac &= 0xFFFFu;
    const uint8_t route = sid_reg[23], mode = sid_reg[24];
    int32_t direct = 0, filt = 0;
    for (int i = 0; i < 3; i++) {
        voice_t *x = &v[i];
        const voice_t *src = &v[i ? i - 1 : 2];  // (the voice before: its sync and ring modulation)
        const uint8_t c = x->ctrl;
        // the oscillator: n cycles (a step of up to 1.4M: under 2^24, so at most one turn a sample)
        if (c & 8) x->msb_rose = 0;
        else {
            const uint32_t old = x->acc, nw = old + (uint32_t)x->freq * n;
            uint32_t k = ((nw + 0x80000u) >> 20) - ((old + 0x80000u) >> 20);   // bit 19 went up k times: the noise steps
            if (k > 16) k = 16;
            for (; k; k--) noise_clock(x);
            x->msb_rose = (uint8_t)(((nw + 0x800000u) >> 24) != ((old + 0x800000u) >> 24));
            x->acc = nw & 0xFFFFFFu;
            if ((c & 2) && src->msb_rose) x->acc = 0;   // hard sync
            x->noise = noise_out(x->lfsr);
        }
        // the envelope
        x->rate_cnt = (uint16_t)(x->rate_cnt + n);
        const uint16_t per = rate[x->state == 0 ? x->ad >> 4 : x->state == 1 ? x->ad & 15u : x->sr & 15u];
        while (x->rate_cnt >= per) {
            x->rate_cnt = (uint16_t)(x->rate_cnt - per);
            if (x->state == 0) { if (++x->env == 0xFF) x->state = 1; x->exp_cnt = 0; }
            else if (x->env && (x->state == 2 || x->env != (x->sr >> 4) * 0x11u)) {
                if (++x->exp_cnt >= exp_period(x->env)) { x->exp_cnt = 0; x->env--; }
            }
        }
        if (!(c & 0xF0) || !x->env) continue;   // no waveform, or silent
        // the waveform (12 bits; more than one chosen: their AND)
        uint32_t w = 0xFFFu;
        if (c & 0x10) { uint32_t m = x->acc & 0x800000u; if (c & 4) m ^= src->acc & 0x800000u; w &= ((m ? ~x->acc : x->acc) >> 11) & 0xFFFu; }
        if (c & 0x20) w &= x->acc >> 12;
        if (c & 0x40) w &= ((x->acc >> 12) >= x->pw || (c & 8)) ? 0xFFFu : 0u;
        if (c & 0x80) w &= x->noise;
        if (i == 2 && (mode & 0x80) && !(route & 4)) continue;   // voice 3 off (and not through the filter)
        const int32_t o = ((int32_t)w - 0x800) * x->env >> 4;   // +-32640
        if (route & (1u << i)) filt += o; else direct += o;
    }
    int32_t hp = 0;
    for (int k = 0; k < 2; k++) {                // the state-variable filter, twice a sample
        hp = filt - lp - ((d_q10 * bp) >> 10);
        bp += (int32_t)(((int64_t)f_q16 * hp) >> 16);
        lp += (int32_t)(((int64_t)f_q16 * bp) >> 16);
        if (bp > (1 << 20)) bp = 1 << 20; else if (bp < -(1 << 20)) bp = -(1 << 20);
        if (lp > (1 << 20)) lp = 1 << 20; else if (lp < -(1 << 20)) lp = -(1 << 20);
    }
    // (the chip's output sits off 0, by about a voice: so the volume register alone moves it, and tunes play
    // samples by writing it thousands of times a second; the mix's high-pass takes the steady part away)
    int32_t out = direct + 24000;
    if (mode & 0x10) out += lp;
    if (mode & 0x20) out += bp;
    if (mode & 0x40) out += hp;
    return out * (int32_t)(mode & 15u) >> 8;     // (a voice at full: about +-1900; the filter's resonance can double it)
}
