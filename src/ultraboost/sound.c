// sound.c - the card's sound chips, made in software, for HDMI (sound.h)
//
// Each register write the CPC makes is queued with its time (the bus's 12 MHz clock: 250 ticks a
// sample at 48 kHz) and played at that time, 300 us late (SOUND_LAG): so sampled sound (a
// volume register written thousands of times a second) keeps its timing.
#include "sound.h"

#include <stdio.h>
#include <string.h>
#include "bus.h"
#include "sid.h"
#if defined(UB_DEVICE) && UB_DEVICE
#include "pico/stdlib.h"
#include "hardware/irq.h"
#define SOUND_X __scratch_x("sound")            // (scratch X: core 1's bank, its stack leaves room)
#define UB_SRAM_DATA __not_in_flash("sound")
#define WQ 64u                                  // writes queued (SOUND_LAG's worth: a PlayCity write is two OUTs, 8 us at least)
#define SOUND_CATCHUP (BUS_TICK_HZ / 50u)       // this far behind: start again from now
#else                                           // the emulator: the host takes the samples once a frame
#define SOUND_X
#define UB_SRAM_DATA
#define WQ 16384u
#define SOUND_CATCHUP (BUS_TICK_HZ / 2u)
#define __compiler_memory_barrier() ((void)0)
#endif

volatile bool sound_hdmi = true, sound_jingle_on = true;
volatile bool sound_cpc_mix = true, sound_pc_mix = true, sound_sid_mix = true;
int16_t sound_ring[SOUND_RING][2];   // (2.7 ms: the vertical blank, 1.6 ms, sends none)
volatile uint32_t sound_wr, sound_rd, sound_under;

// ---------------------------------------------------------------- an AY-3-8912 (the PSG)
// Its tone counters step at clock / 8 (a tone of period p is clock / (16 p)), the noise at clock / 16,
// the envelope one of its 16 steps each 2 x period of those ticks (a whole ramp: 256 x period / clock).
typedef struct {
    uint8_t r[16];
    uint32_t step;                              // ticks a sample, Q16 (clock / 8 / 48000)
    uint32_t frac;
    uint16_t tc[3];
    uint8_t tout[3];
    uint32_t nc;                                // noise: ticks since its last step
    uint8_t nout;
    uint32_t lfsr;
    uint32_t ec;
    uint8_t estep, eatt, ehold, evol;
} ay_t;

#define CHIPS 4                                 // the CPC's, PlayCity's right and left, the card's
enum { AY_CPC, AY_PC_R, AY_PC_L, AY_CARD, SND_SID };   // (SND_SID: the queue's, for sid.c; not an ay_t)
static ay_t SOUND_X chip[CHIPS];

// the DAC's 16 levels (a measured AY-3-8910's, in parts of the loudest), scaled for the mix
static const uint16_t UB_SRAM_DATA level[16] = { 0, 32, 45, 66, 96, 138, 198, 312, 372, 597, 840, 1065, 1410, 1809, 2259, 3000 };

static void ay_clock(ay_t *c, uint32_t hz) { c->step = (uint32_t)(((uint64_t)hz << 16) / (8u * SOUND_RATE)); }

static void ay_env_start(ay_t *c) {
    c->ec = 0; c->estep = 0; c->ehold = 0;
    c->eatt = (c->r[13] & 4) ? 1 : 0;
    c->evol = c->eatt ? 0 : 15;
}

static void ay_write(ay_t *c, unsigned reg, uint8_t v) {
    static const uint8_t UB_SRAM_DATA mask[16] = { 0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF, 0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF };
    reg &= 15;
    c->r[reg] = v & mask[reg];
    if (reg == 13) ay_env_start(c);
}

static void ay_quiet(ay_t *c) {
    for (unsigned r = 0; r < 14; r++) c->r[r] = 0;
    c->r[7] = 0x3F;                             // tone and noise off on all three
    ay_env_start(c);
}

// one sample: each channel's mean over the ticks it covers (out[0..2], 0..3000). The chip steps from
// event to event (a tone's edge, a noise or envelope step), not tick by tick: a few steps a sample. A
// tone's on-time is measured exactly; the noise and envelope are as they stand at the sample's end.
// A chip with all three volumes at 0 is silent whatever else it does: nothing to work out.
static void UB_FAST(ay_env_step)(ay_t *c) {
    if (++c->estep == 16) {                     // a ramp done: per the shape (CONT ATT ALT HOLD)
        const uint8_t s = c->r[13];
        c->estep = 0;
        if (!(s & 8)) { c->ehold = 1; c->evol = 0; }
        else if (s & 1) { c->ehold = 1; c->evol = (c->eatt ^ ((s >> 1) & 1)) ? 15 : 0; }
        else if (s & 2) c->eatt ^= 1;
    }
    if (!c->ehold) c->evol = c->eatt ? c->estep : 15 - c->estep;
}
static void UB_FAST(ay_sample)(ay_t *c, uint32_t out[3]) {
    c->frac += c->step;
    uint32_t n = c->frac >> 16;
    c->frac &= 0xFFFF;
    if (!n) n = 1;
    out[0] = out[1] = out[2] = 0;
    if (!(c->r[8] | c->r[9] | c->r[10])) return;
    const uint32_t inv = 65536u / n;            // (one division a chip, not one a channel)
    const uint8_t mix = c->r[7];
    const uint32_t np2 = 2u * (c->r[6] ? c->r[6] : 1u);   // noise: a step each 2 x period ticks
    c->nc += n;
    if (c->nc >= np2) {
        if (c->nc >= 8u * np2) c->nc %= np2;    // (the period just made shorter: no long catching up)
        else while (c->nc >= np2) {
            c->nc -= np2;
            const uint32_t bit = (c->lfsr ^ (c->lfsr >> 3)) & 1;
            c->lfsr = (c->lfsr >> 1) | (bit << 16);
            c->nout = c->lfsr & 1;
        }
    }
    if (!c->ehold) {
        const uint32_t ep = (uint32_t)(c->r[11] | c->r[12] << 8), ep2 = 2u * (ep ? ep : 1u);
        c->ec += n;
        if (c->ec >= 32u * ep2) c->ec %= ep2;
        while (c->ec >= ep2 && !c->ehold) { c->ec -= ep2; ay_env_step(c); }
    }
    for (int i = 0; i < 3; i++) {
        uint32_t p = (uint32_t)(c->r[2 * i] | c->r[2 * i + 1] << 8);
        if (!p) p = 1;
        if (c->tc[i] >= p) { c->tc[i] = 0; c->tout[i] ^= 1; }
        uint32_t on = 0, left = n;              // the ticks this sample with the tone high
        while (left) {
            uint32_t k = p - c->tc[i];
            if (k > left) k = left;
            if (c->tout[i]) on += k;
            c->tc[i] = (uint16_t)(c->tc[i] + k);
            left -= k;
            if (c->tc[i] >= p) { c->tc[i] = 0; c->tout[i] ^= 1; }
        }
        if (!((c->nout | (mix >> (3 + i))) & 1)) continue;   // the noise on and low: off
        const uint8_t v = c->r[8 + i];
        const uint32_t lv = level[(v & 0x10) ? c->evol : (v & 15)];
        out[i] = (mix >> i) & 1 ? lv : (lv * on * inv) >> 16;   // (tone off: the level steady, as DC)
    }
}

// ---------------------------------------------------------------- the writes, queued by core 1
// (one producer, core 1; one consumer, sound_fill on core 0)
// A write in 4 bytes (SRAM is short): b31-16 its time in 16ths of a bus tick (0.75 MHz: it wraps in 87 ms,
// and a write waits SOUND_LAG at most), b15-13 the chip, b12-8 the register (AY: 16 PlayCity's clock, 17 the
// whole chip quiet; SID 0-28, 31 the whole chip quiet), b7-0 the value
// (the emulator: 8 bytes, the time whole, as it takes the samples only once a frame)
#if defined(UB_DEVICE) && UB_DEVICE
typedef uint32_t wq_t;
#define WQ_PACK(t, x) ((t) >> 4 << 16 | (x))
#define WQ_AHEAD(w)   ((int32_t)(int16_t)((uint16_t)((w) >> 16) - (uint16_t)(s_t >> 4)) * 16)   // its time - s_t (bus ticks)
#else
typedef uint64_t wq_t;
#define WQ_PACK(t, x) ((uint64_t)(t) << 32 | (x))
#define WQ_AHEAD(w)   ((int32_t)((uint32_t)((w) >> 32) - s_t))
#endif
static wq_t wq[WQ];   // (main SRAM: scratch X is full)
static __attribute__((noinline)) void play(wq_t w);   // (flash: once a register write)
#define WQ_CHIP(w) (((w) >> 13) & 7u)
#define WQ_REG(w)  (((w) >> 8) & 31u)
#define WQ_VAL(w)  ((uint8_t)(w))
static volatile uint32_t wq_in, wq_out;
volatile uint32_t sound_wq_full, sound_wq_late;

static __attribute__((noinline, optimize("Os"))) void UB_FAST(queue)(uint32_t t, unsigned which, unsigned reg, uint8_t val) {
    const uint32_t i = wq_in;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    if (i - wq_out >= WQ) { play(wq[wq_out % WQ]); wq_out++; }   // (the emulator, one thread: nobody taking the sound -> the oldest done now)
#endif
    if (i - wq_out >= WQ) { sound_wq_full++; return; }
    wq[i % WQ] = WQ_PACK(t, (uint32_t)which << 13 | (uint32_t)reg << 8 | val);
    __compiler_memory_barrier();
    wq_in = i + 1;
}

void sound_sid_queue(uint32_t t, unsigned reg, uint8_t v) { queue(t, SND_SID, reg, v); }   // (sidtune.c: its tune's writes; core 1)

// The CPC's PPI as the PSG sees it: port A the data, port C bits 7 and 6 its BDIR BC1
// (11 select a register, 10 write it, 01 read, 00 nothing)
static uint8_t ppi_a, ppi_c, psg_sel, pc_sel[2];
static bool ctc_tc_next;                        // the CTC's channel 0: a time constant comes next
static uint32_t ev_t;
static void pc_reset(uint32_t t);
static __attribute__((optimize("Os"))) void UB_FAST(psg_function)(void) {
    switch (ppi_c >> 6) {
    case 3: psg_sel = ppi_a & 15; break;
    case 2: queue(ev_t, AY_CPC, psg_sel, ppi_a); break;
    default: break;
    }
}
__attribute__((optimize("Os"))) void UB_FAST(sound_io_write)(uint16_t a, uint8_t d, uint32_t t) {
    ev_t = t;
    if (!(a & 0x0800)) {                        // the PPI (A11 = 0): A9 A8 = port A, B, C, control
        switch ((a >> 8) & 3) {
        case 0: ppi_a = d; break;
        case 2: ppi_c = d; psg_function(); break;
        case 3:
            if (d & 0x80) { ppi_c = 0; break; } // a mode set clears the outputs
            if (d & 1) ppi_c |= (uint8_t)(1u << ((d >> 1) & 7)); else ppi_c &= (uint8_t)~(1u << ((d >> 1) & 7));
            psg_function();
            break;
        default: break;
        }
        return;
    }
    if (a >= 0x3AC0 && a < 0x3AC0 + SID_REGS) { queue(ev_t, SND_SID, a - 0x3AC0u, d); return; }   // a SID as Speak&SID's: &FAC0 + register
    switch (a) {                                // PlayCity (&F8xx, &F9xx: A13-A0 0x38xx, 0x39xx)
    case 0x3984: pc_sel[0] = d & 15; break;
    case 0x3988: pc_sel[1] = d & 15; break;
    case 0x3884: queue(ev_t, AY_PC_R, pc_sel[0], d); break;
    case 0x3888: queue(ev_t, AY_PC_L, pc_sel[1], d); break;
    case 0x3880:                                // the CTC's channel 0: a control word, then maybe its time constant
        if (ctc_tc_next) { ctc_tc_next = false; queue(ev_t, AY_PC_R, 16, d); }
        else if (d & 1) ctc_tc_next = (d & 4) != 0;   // (bit 0 clear: an interrupt vector, not a clock)
        break;
    case 0x38FF:                                // the peripheral soft reset: both PlayCity chips quiet, the clock back to 2 MHz
        pc_reset(ev_t);
        break;
    default: break;
    }
}

// (a queued "register 17" is the whole chip made quiet, one entry rather than 14; register 16 PlayCity's clock)
static __attribute__((noinline, optimize("Os"))) void UB_FAST(pc_reset)(uint32_t t) {
    queue(t, AY_PC_R, 17, 0); queue(t, AY_PC_L, 17, 0);
    queue(t, AY_PC_R, 16, 0xFF);               // (0xFF: no time constant, 2 MHz)
    ctc_tc_next = false;
}

void sound_reset(void) {                        // (core 1: the CPC's /RESET; in flash: rare, and core 1 waits elsewhere while the flash is written)
    queue(bus_now(), AY_CPC, 17, 0);
    queue(bus_now(), SND_SID, 31, 0);
    pc_reset(bus_now());
}

// PlayCity's PSG clock from its CTC's channel 0 time constant: Arkos Tracker's PSGFrequenciesToYMZFlag
// table, as LambdaSpeak 4 decoded it (docs/playcity.md, checked against MAME and ReSeT #10 there): 1 the
// CPC's 1 MHz, 4 the ZX's 1.75 MHz; no constant yet (power-up, &F8FF) 2 MHz, the Atari ST's
static uint32_t playcity_hz(uint8_t tc) {
    static const uint32_t hz[16] = { 1990000, 1000000, 1500000, 1670000, 1750000, 1800000, 1830000, 1860000,
                                     1880000, 1890000, 1900000, 1910000, 1920000, 1920000, 1930000, 1930000 };
    return tc < 16 ? hz[tc] : 2000000u;
}

// ---------------------------------------------------------------- the jingle (the card's own chip)
// In time with the start-up screen (splash.c): 1.2 s in, the mascot runs across for 1.9 s (a rising
// arpeggio, the bass under it), then the logo stands (a chord dying away). ms from the screen's start.
static uint32_t jingle_ms = 0xFFFFFFFFu, tone_hz;
static volatile bool jingle_req;                // (asked from either core: done by sound_fill)
static volatile int tone_req = -1;
static uint32_t jingle_sub;
#define J_RUN   1200u
#define J_STEP  79u                             // 24 steps: 1.9 s
#define J_END   1900u
// a note's tone period at 2 MHz (62500 Hz / f), from a table of one octave: no exp2f (which brings the SDK's
// double maths into SRAM)
static const uint32_t oct[12] = {       // 62500 / f x 16 for MIDI notes 60-71 (C4-B4)
    3822, 3608, 3405, 3214, 3034, 2863, 2703, 2551, 2408, 2273, 2145, 2025 };
static uint16_t tp_of(int midi) {
    int n = midi - 60, sh = 0;
    while (n < 0) { n += 12; sh--; }
    while (n >= 12) { n -= 12; sh++; }
    const uint32_t v = oct[n];
    return (uint16_t)(sh >= 0 ? ((v >> sh) + 8) >> 4 : ((v << -sh) + 8) >> 4);
}
static void card(unsigned r, uint8_t v) { ay_write(&chip[AY_CARD], r, v); }
static void card_note(int ch, int midi) { const uint16_t p = tp_of(midi); card(2u * (unsigned)ch, (uint8_t)p); card(2u * (unsigned)ch + 1, (uint8_t)(p >> 8)); }
static __attribute__((noinline)) void jingle_tick(uint32_t ms) {   // (in flash: a call a millisecond, while it plays)          // the card's chip at ms
    static const uint8_t run[24] = { 60, 64, 67, 72, 64, 67, 72, 76, 67, 72, 76, 79, 72, 76, 79, 84, 76, 79, 84, 88, 79, 84, 88, 91 };
    if (ms < J_RUN) return;
    const uint32_t k = ms - J_RUN;
    if (k < J_END) {
        const uint32_t s = k / J_STEP, in = k % J_STEP;
        if (k == 0) { card(7, 0x3C); card(10, 0); }               // A and B tone, no noise
        if (in == 0) {
            card_note(0, run[s]);
            if (s % 4 == 0) card_note(1, s < 8 ? 48 : s < 16 ? 53 : 55);
        }
        card(8, (uint8_t)(in < 8 ? 13 : in < 30 ? 11 : 9));       // each note a quick pluck
        card(9, (uint8_t)(s % 4 == 0 && in < 40 ? 11 : s % 4 == 0 ? 8 : 7));
        return;
    }
    const uint32_t f = k - J_END;               // the logo: a C major chord, G5 then up to C6 on top, dying away
    if (f == 0) {
        card(7, 0x38);
        card_note(0, 79); card_note(1, 76); card_note(2, 60);
        card(11, 0x50); card(12, 0x12);         // (a 1.2 s ramp: 256 x 4688 / 1 MHz)
        card(13, 0x00);                         // down once, then silent
        card(8, 14); card(9, 0x10); card(10, 0x10);
    }
    if (f == 90) { card_note(0, 84); card(8, 0x10); card(13, 0x00); }
    if (f == 1500) { card(7, 0x3F); card(8, 0); card(9, 0); card(10, 0); jingle_ms = 0xFFFFFFFFu; }
}
void sound_jingle(void) { if (sound_jingle_on) jingle_req = true; }
void sound_test_tone(int hz) { tone_req = hz > 0 ? hz : 0; }
static void requests(void) {                    // (sound_fill)
    if (jingle_req) { jingle_req = false; ay_quiet(&chip[AY_CARD]); tone_hz = 0; jingle_sub = 0; jingle_ms = 0; }
    const int hz = tone_req;
    if (hz >= 0) {
        tone_req = -1;
        tone_hz = (uint32_t)hz; jingle_ms = 0xFFFFFFFFu;
        ay_quiet(&chip[AY_CARD]);
        if (hz) {
            const uint32_t p = 62500u / (uint32_t)hz;
            card(0, (uint8_t)p); card(1, (uint8_t)(p >> 8)); card(7, 0x3E); card(8, 12);
        }
    }
}

// ---------------------------------------------------------------- making the samples
#define SOUND_LAG (BUS_TICK_HZ / 10000u * 3u)   // 300 us: every write up to a sample's time is in the queue by then
                                                // (core 1 takes the bus's events within its 100 us, CV_LAG)
#define TICKS_PER_SAMPLE (BUS_TICK_HZ / SOUND_RATE)
static __attribute__((noinline)) void play(wq_t w) {   // a queued write done
    const unsigned reg = WQ_REG(w);
    if (WQ_CHIP(w) == SND_SID) { if (reg == 31) sid_reset(); else if (reg == 30) sid_clock(WQ_VAL(w) ? 985248u : 1000000u); else sid_write(reg, WQ_VAL(w)); return; }
    if (reg == 16) { const uint32_t hz = playcity_hz(WQ_VAL(w)); ay_clock(&chip[AY_PC_R], hz); ay_clock(&chip[AY_PC_L], hz); }
    else if (reg == 17) ay_quiet(&chip[WQ_CHIP(w)]);
    else ay_write(&chip[WQ_CHIP(w)], reg, WQ_VAL(w));
}

static uint32_t s_t;                            // the next sample's time
static bool s_started;
volatile uint32_t sound_made, sound_peak;

// the writes up to s_t played, then one sample made (L R), s_t moved on
static void UB_FAST(make_sample)(int16_t out[2]) {
    while (wq_out != wq_in) {                   // the writes up to this sample
        const wq_t w = wq[wq_out % WQ];
        const int32_t d = WQ_AHEAD(w);
        if (d > 0) break;
        if (d < -(int32_t)(2 * TICKS_PER_SAMPLE)) sound_wq_late++;   // (came after its sample was made: SOUND_LAG too short)
        play(w);
        wq_out++;
    }
    if (jingle_ms != 0xFFFFFFFFu && ++jingle_sub >= SOUND_RATE / 1000u) { jingle_sub = 0; jingle_tick(jingle_ms); if (jingle_ms != 0xFFFFFFFFu) jingle_ms++; }
    uint32_t a[3], r[3], l[3], c[3];
    ay_sample(&chip[AY_CPC], a);
    ay_sample(&chip[AY_PC_R], r);
    ay_sample(&chip[AY_PC_L], l);
    int32_t L = 0, R = 0;
    if (sound_cpc_mix) { L = (int32_t)(a[0] + a[1] / 2); R = (int32_t)(a[2] + a[1] / 2); }   // the CPC's: A left, B both, C right
    if (sound_pc_mix) {                                                                      // PlayCity's
        R += (int32_t)(r[0] + r[1] + r[2]) * 2 / 3;
        L += (int32_t)(l[0] + l[1] + l[2]) * 2 / 3;
    }
    { const int32_t m = sid_sample(); if (sound_sid_mix) { L += m; R += m; } }   // the SID, in the middle
    if (jingle_ms != 0xFFFFFFFFu || tone_hz) {
        ay_sample(&chip[AY_CARD], c);
        const int32_t m = (int32_t)(c[0] + c[1] + c[2]);
        L += m; R += m;
    }
    L *= 2; R *= 2;                             // (a full CPC chord, all three at 15: about -9 dB)
    // The chips' output is never below 0: a CPC's capacitor takes that away, and so does this (a
    // first-order high-pass at about 6 Hz), or every start and stop of a sound would click
    static int32_t xl, xr, yl, yr;              // (y in 1/256ths)
    yl += (L - xl) * 256 - yl / 1024; xl = L;
    yr += (R - xr) * 256 - yr / 1024; xr = R;
    L = yl / 256; R = yr / 256;
    if (L > 32767) L = 32767; else if (L < -32768) L = -32768;
    if (R > 32767) R = 32767; else if (R < -32768) R = -32768;
    out[0] = (int16_t)L; out[1] = (int16_t)R;
    { const uint32_t m = (uint32_t)(L < 0 ? -L : L) > (uint32_t)(R < 0 ? -R : R) ? (uint32_t)(L < 0 ? -L : L) : (uint32_t)(R < 0 ? -R : R); if (m > sound_peak) sound_peak = m; }
    sound_made++;
    s_t += TICKS_PER_SAMPLE;
}

// (no sound sent: the writes kept, nothing made); else false when time to make from s_t
static bool fill_start(uint32_t now) {
    requests();
    if (!sound_hdmi) {
        while (wq_out != wq_in) { play(wq[wq_out % WQ]); wq_out++; }
        s_started = false;
        return false;
    }
    if (!s_started || (int32_t)(now - SOUND_LAG - s_t) > (int32_t)SOUND_CATCHUP) {   // (the start, or far behind: from now)
        s_t = now - SOUND_LAG; s_started = true;
    }
    return true;
}

#if defined(UB_DEVICE) && UB_DEVICE

// ---------------------------------------------------------------- the console's "pctest" (core 1)
// PlayCity and the CPC's PSG written as a CPC program would, through sound_io_write (the path the bus
// takes): so the chips, the CTC's clock and the soft reset can be tried before the CPC bus is wired.
// 1: a tune (a made-up one) on PlayCity's six channels and the CPC's A; 2: the heaviest work for the
// sample maker (all nine channels with the shortest tone, noise and envelope periods, quiet) and the
// six volumes written 8000 times a second; 3: the tune at the CPC's 1 MHz (the CTC's time constant 1)
volatile uint8_t sound_test, sound_test_run;
static uint8_t tst_was;
static uint32_t tst_t, tst_d, tst_frame, tst_age;
static void tout(uint16_t a, uint8_t d) { sound_io_write(a, d, bus_now()); }
static void pcw(int left, unsigned r, uint8_t v) { tout(left ? 0x3988 : 0x3984, (uint8_t)r); tout(left ? 0x3888 : 0x3884, v); }
static void psgw(unsigned r, uint8_t v) {       // port A the register, C select; A the value, C write; C idle
    tout(0x3400, (uint8_t)r); tout(0x3600, 0xC0); tout(0x3600, 0x00);
    tout(0x3400, v); tout(0x3600, 0x80); tout(0x3600, 0x00);
}
static void pc_note(int left, int ch, int midi, int at2mhz) {   // (tp_of: 1 MHz periods; 2 MHz an octave's worth more)
    const uint16_t p = tp_of(at2mhz ? midi - 12 : midi);
    pcw(left, 2u * (unsigned)ch, (uint8_t)p); pcw(left, 2u * (unsigned)ch + 1, (uint8_t)(p >> 8));
}
static void tune_frame(uint32_t f, int at2) {   // 50 times a second
    static const uint8_t mel[32] = { 69, 0, 72, 0, 76, 0, 74, 72, 71, 0, 72, 0, 74, 0, 0, 0,
                                     69, 0, 72, 0, 76, 0, 79, 77, 76, 0, 74, 0, 72, 0, 71, 0 };
    static const uint8_t root[4] = { 45, 41, 48, 43 };
    static const uint8_t chord[4][3] = { { 57, 60, 64 }, { 53, 57, 60 }, { 55, 60, 64 }, { 55, 59, 62 } };
    const uint32_t s = f / 6, in = f % 6, ci = (s / 16) % 4;
    if (f == 0) { pcw(0, 7, 0x1C); pcw(1, 7, 0x18); pcw(0, 6, 1); pcw(1, 6, 6); psgw(7, 0x3E); }
    // right: A the tune, B the bass, C a hi-hat (noise)
    if (in == 0 && mel[s % 32]) { pc_note(0, 0, mel[s % 32], at2); tst_age = 0; }
    pcw(0, 8, (uint8_t)(tst_age < 2 ? 14 : tst_age < 10 ? 12 : tst_age < 24 ? 9 : 0));
    if (in == 0 && s % 2 == 0) pc_note(0, 1, root[ci] + (s % 4 == 2 ? 12 : 0), at2);
    pcw(0, 9, (uint8_t)(in < 3 ? 13 : 10));
    pcw(0, 10, (uint8_t)(s % 2 == 1 && in < 2 ? 9 : 0));
    // left: A the chord broken up, B a pad on the envelope, C a kick
    pc_note(1, 0, chord[ci][f % 3] + 12, at2);
    pcw(1, 8, 9);
    if (s % 16 == 0 && in == 0) { pc_note(1, 1, chord[ci][0], at2); pcw(1, 11, 0x00); pcw(1, 12, 0x08); pcw(1, 13, 0x0E); pcw(1, 9, 0x10); }
    if (s % 4 == 0 && in < 4) { static const uint16_t kp[4] = { 200, 400, 800, 1600 }; pcw(1, 4, (uint8_t)kp[in]); pcw(1, 5, (uint8_t)(kp[in] >> 8)); pcw(1, 10, (uint8_t)(15 - 3 * in)); }
    else pcw(1, 10, 0);
    // the CPC's A: the tune an octave down, a step late, soft
    if (in == 0 && s && mel[(s - 1) % 32]) { const uint16_t p = tp_of(mel[(s - 1) % 32] - 12); psgw(0, (uint8_t)p); psgw(1, (uint8_t)(p >> 8)); }
    psgw(8, (uint8_t)(in < 3 ? 8 : 6));
    tst_age++;
}
// the SID's: its frequency register at 1 MHz (f x 2^24 / 1 MHz) for a MIDI note, from the same table
static void sidw(unsigned r, uint8_t v) { tout((uint16_t)(0x3AC0u + r), v); }
static void sid_note(int vc, int midi) {
    int n = midi - 60, sh = 0;
    while (n < 0) { n += 12; sh--; }
    while (n >= 12) { n -= 12; sh++; }
    const uint32_t b = 16777216u / oct[n], f = sh >= 0 ? b << sh : b >> -sh;
    sidw(7u * (unsigned)vc, (uint8_t)f); sidw(7u * (unsigned)vc + 1, (uint8_t)(f >> 8));
}
static void sid_frame(uint32_t f) {             // pctest 4: a tune on the SID, 50 times a second
    static const uint8_t mel[32] = { 69, 0, 72, 0, 76, 0, 74, 72, 71, 0, 72, 0, 74, 0, 0, 0,
                                     69, 0, 72, 0, 76, 0, 79, 77, 76, 0, 74, 0, 72, 0, 71, 0 };
    static const uint8_t root[4] = { 45, 41, 48, 43 };
    const uint32_t s = f / 6, in = f % 6, ci = (s / 16) % 4;
    if (f == 0) {
        sidw(24, 0x1F);                         // low pass, volume 15
        sidw(23, 0xA2);                         // resonance 10, voice 2 through the filter
        sidw(5, 0x0A); sidw(6, 0x84);           // the lead: quick attack, sustain 8, release 4
        sidw(12, 0x08); sidw(13, 0x30);         // the bass
        sidw(19, 0x06); sidw(20, 0x00);         // the drums
    }
    const uint32_t pw = 0x300u + ((f * 24u) & 0x7FFu);   // the lead's pulse width sweeping (PWM)
    sidw(2, (uint8_t)pw); sidw(3, (uint8_t)(pw >> 8));
    if (in == 0 && mel[s % 32]) { sid_note(0, mel[s % 32]); sidw(4, 0x40); sidw(4, 0x41); }
    if (in == 0 && s % 2 == 0) { sid_note(1, root[ci] + (s % 4 == 2 ? 12 : 0)); sidw(11, 0x20); sidw(11, 0x21); }
    const uint32_t fc = 150u + ((f * 6u) % 900u);   // the bass's cutoff sweeping up, again and again
    sidw(21, (uint8_t)(fc & 7u)); sidw(22, (uint8_t)(fc >> 3));
    if (s % 4 == 0 && in < 3) { sid_note(2, 45 - 7 * (int)in); if (!in) { sidw(18, 0x10); sidw(18, 0x11); } }   // a kick: a falling triangle
    else if (s % 4 == 2 && in == 0) { sidw(14, 0x00); sidw(15, 0x50); sidw(18, 0x80); sidw(18, 0x81); }   // a snare: noise
    else if (in == 3) sidw(18, 0x10);           // (gate off)
}

static void heavy_start(void) {
    for (unsigned vc = 0; vc < 3; vc++) {       // the SID too: all three voices at their busiest (noise and pulse, ring and sync), quiet
        sidw(7 * vc, 0xFF); sidw(7 * vc + 1, 0xFF); sidw(7 * vc + 2, 0x00); sidw(7 * vc + 3, 0x08);
        sidw(7 * vc + 5, 0x00); sidw(7 * vc + 6, 0xF0); sidw(7 * vc + 4, 0xC7);
    }
    sidw(21, 7); sidw(22, 0xFF); sidw(23, 0xF7); sidw(24, 0x71);   // all through the filter, every mode, volume 1
    for (int left = 0; left < 2; left++) {
        for (unsigned r = 0; r < 6; r++) pcw(left, r, (uint8_t)(r & 1 ? 0 : 1 + r / 2));
        pcw(left, 6, 1); pcw(left, 7, 0x00);        // tone and noise on all three
        pcw(left, 11, 1); pcw(left, 12, 0); pcw(left, 13, 0x0E);
    }
    for (unsigned r = 0; r < 6; r++) psgw(r, (uint8_t)(r & 1 ? 0 : 1 + r / 2));
    psgw(6, 1); psgw(7, 0x00); psgw(8, 1); psgw(9, 1); psgw(10, 1); psgw(11, 1); psgw(12, 0); psgw(13, 0x0E);
}
void sound_test_poll(void) {                    // core 1, while sound_test_run
    const uint32_t now = bus_now();
    const uint8_t m = sound_test;
    if (m != tst_was) {                         // a new test: from a quiet PlayCity (the soft reset) and PSG
        tst_was = m; tst_frame = 0; tst_age = 99; tst_t = tst_d = now;
        tout(0x38FF, 0);
        for (unsigned r = 0; r < 14; r++) psgw(r, r == 7 ? 0x3F : 0);
        for (unsigned r = 0; r < SID_REGS; r++) sidw(r, 0);
        if (m == 3) { tout(0x3880, 0x05); tout(0x3880, 1); }   // the CTC: a time constant follows, 1 (the CPC's 1 MHz)
        if (m == 2) heavy_start();
    }
    if (!m) { sound_test_run = 0; return; }
    if (m == 2) {
        uint32_t k = 0;
        while ((int32_t)(now - tst_d) >= 0 && k++ < 4) {
            tst_d += BUS_TICK_HZ / 8000u;
            const uint8_t v = (uint8_t)((tst_frame++ >> 3) & 1 ? 2 : 1);
            for (int left = 0; left < 2; left++) for (unsigned r = 8; r < 11; r++) pcw(left, r, v);
        }
        if ((int32_t)(now - tst_d) > (int32_t)(BUS_TICK_HZ / 100)) tst_d = now;
        return;
    }
    if ((int32_t)(now - tst_t) >= 0) {
        tst_t += BUS_TICK_HZ / 50u;
        if ((int32_t)(now - tst_t) > (int32_t)(BUS_TICK_HZ / 10)) tst_t = now;
        if (m == 4) sid_frame(tst_frame++); else tune_frame(tst_frame++, m != 3);
    }
}

static uint fill_irq;
volatile uint32_t sound_fill_ticks, sound_fill_max;   // the time sound_fill took (bus ticks: all of it, the longest)

// Where the samples are made: core 1 (sound_poll1, in its loop; the default) or core 0 (sound_fill, an
// interrupt the scan-out raises every 16 lines). Core 0 draws; core 1 only follows the bus, and has time over.
volatile bool sound_core1 = true;

// core 1's loop: when 8 samples are due (167 us), those 8 (about 10 us at the most: the bus's events wait in
// their ring meanwhile). The usual path stays in SRAM; the rest (requests, the start, no sound) is in flash.
void UB_FAST(sound_poll1)(void) {
    if (!sound_core1) return;
    const uint32_t now = bus_now();
    if (s_started && sound_hdmi && !jingle_req && tone_req < 0) {
        const int32_t due = (int32_t)(now - SOUND_LAG - s_t);
        if (due < (int32_t)(8 * TICKS_PER_SAMPLE)) return;                   // (not yet: the usual)
        if (due > (int32_t)SOUND_CATCHUP) s_t = now - SOUND_LAG;              // (far behind: from now)
    } else if (!fill_start(now)) return;
    for (unsigned k = 0; k < 8 && sound_wr - sound_rd < SOUND_RING; k++) {
        make_sample(sound_ring[sound_wr % SOUND_RING]);
        __compiler_memory_barrier();
        sound_wr++;
    }
    const uint32_t took = bus_now() - now;
    sound_fill_ticks += took;
    if (took > sound_fill_max) sound_fill_max = took;
}

static void sound_fill(void) {
    if (sound_core1) return;
    const uint32_t now = bus_now();
    if (fill_start(now))
        while (sound_wr - sound_rd < SOUND_RING && (int32_t)(now - SOUND_LAG - s_t) >= 0) {
            make_sample(sound_ring[sound_wr % SOUND_RING]);
            __compiler_memory_barrier();
            sound_wr++;
        }
    const uint32_t took = bus_now() - now;
    sound_fill_ticks += took;
    if (took > sound_fill_max) sound_fill_max = took;
}

void __not_in_flash_func(sound_kick)(void) { ((volatile uint32_t *)(PPB_BASE + M33_NVIC_ISPR0_OFFSET))[fill_irq / 32] = 1u << (fill_irq % 32); }   // (SRAM: the scan-out calls it)

void sound_init(void) {
    for (int i = 0; i < CHIPS; i++) { memset(&chip[i], 0, sizeof chip[i]); chip[i].lfsr = 1; ay_quiet(&chip[i]); }
    ay_clock(&chip[AY_CPC], 1000000);
    ay_clock(&chip[AY_PC_R], 2000000);
    ay_clock(&chip[AY_PC_L], 2000000);
    ay_clock(&chip[AY_CARD], 1000000);
    sid_reset();
    fill_irq = (uint)user_irq_claim_unused(true);
    irq_set_exclusive_handler(fill_irq, sound_fill);
    irq_set_priority(fill_irq, 0x80);           // under the scan-out (0) and over the live rows (0xC0)
    irq_set_enabled(fill_irq, true);
}

#else
void sound_init(void) {
    for (int i = 0; i < CHIPS; i++) { memset(&chip[i], 0, sizeof chip[i]); chip[i].lfsr = 1; ay_quiet(&chip[i]); }
    ay_clock(&chip[AY_CPC], 1000000);
    ay_clock(&chip[AY_PC_R], 2000000);
    ay_clock(&chip[AY_PC_L], 2000000);
    ay_clock(&chip[AY_CARD], 1000000);
    sid_reset();
    wq_in = wq_out = 0; s_started = false; jingle_ms = 0xFFFFFFFFu; tone_hz = 0; tone_req = -1; jingle_req = false;
    ppi_a = ppi_c = psg_sel = 0; pc_sel[0] = pc_sel[1] = 0; ctc_tc_next = false;
}
void sound_kick(void) {}
unsigned sound_host_make(uint32_t now, int16_t *out, unsigned max) {
    unsigned n = 0;
    if (!fill_start(now)) return 0;
    while (n < max && (int32_t)(now - SOUND_LAG - s_t) >= 0) { make_sample(out + 2 * n); n++; }
    return n;
}
#endif

void sound_status(char *out, int n) {
    const ay_t *c = &chip[AY_CPC];
    snprintf(out, (size_t)n,
             "HDMI sound %s, jingle %s; made %lu, taken %lu, short %lu, queue full %lu, writes late %lu, loudest %lu\n"
             "CPC's AY: %02X%02X %02X%02X %02X%02X N%02X M%02X V%02X %02X %02X E%02X%02X S%02X\n"
             "SID: %02X%02X %02X %02X%02X %02X | %02X%02X %02X %02X%02X %02X | %02X%02X %02X %02X%02X %02X | FC %02X%02X R %02X M %02X\n",
             sound_hdmi ? "on" : "off (DVI)", sound_jingle_on ? "on" : "off", (unsigned long)sound_made, (unsigned long)sound_rd,
             (unsigned long)sound_under, (unsigned long)sound_wq_full, (unsigned long)sound_wq_late, (unsigned long)sound_peak,
             c->r[1], c->r[0], c->r[3], c->r[2], c->r[5], c->r[4], c->r[6], c->r[7], c->r[8], c->r[9], c->r[10], c->r[12], c->r[11], c->r[13],
             sid_reg[1], sid_reg[0], sid_reg[4], sid_reg[3], sid_reg[2], sid_reg[5], sid_reg[8], sid_reg[7], sid_reg[11], sid_reg[10], sid_reg[9], sid_reg[12],
             sid_reg[15], sid_reg[14], sid_reg[18], sid_reg[17], sid_reg[16], sid_reg[19], sid_reg[22], sid_reg[21], sid_reg[23], sid_reg[24]);
}
