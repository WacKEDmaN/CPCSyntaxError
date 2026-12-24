// cpcvid.c - the CPC's own screen, rebuilt from what the card sees on the bus (see cpcvid.h)
#include "cpcvid.h"
#include "hal.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(UB_DEVICE) && UB_DEVICE
#include "pico/platform.h"
#define CV_HOT(name) __not_in_flash_func(name)      // core 1's every event, and the DVI interrupt
#define CV_RAM(name) __not_in_flash(#name)          // a table the DVI interrupt reads: it runs while the flash is written
#else
#define CV_HOT(name) name
#define CV_RAM(name)
#endif

volatile uint8_t cpcvid_screen, cpcvid_output, cpcvid_shape, cpcvid_start, cpcvid_auto, cpcvid_recording, cpcvid_edges;
uint8_t cpcvid_crtc = 1;
cpcvid_stats_t cpcvid_stats;

// ---------------------------------------------------------------- what the CPC set
static uint8_t *ram;                            // the copy of the 64K (card memory)
static uint8_t crtc[18], crtc_sel;
static uint8_t ga_pen, ga_mode_req, ga_ram;
volatile uint8_t cpcvid_ga_rom = 0x81, cpcvid_ga_ram = 0xC0, cpcvid_no_banks;
static uint16_t pen_cv[17];                     // pens 0-15 and the border (16): colour values (cv_rgb)
static bool asic_unlocked;
static uint8_t asic_rmr2, unlock_at;
static uint8_t asic_pal[64];                    // the Plus's palette registers (&6400-&643F)

// A colour value: 0x1000 | a Gate Array hardware colour (0-31), or a Plus 12-bit colour
// (%GGGGRRRRBBBB). The Gate Array's 32 hardware colours: each gun off, half or full.
#define H 0x80
#define F 0xFF
static const uint32_t CV_RAM(ga_rgb) ga_rgb[32] = {
    H << 16 | H << 8 | H, H << 16 | H << 8 | H, 0 << 16 | F << 8 | H, F << 16 | F << 8 | H,   //  0 white, white, sea green, pastel yellow
    0 << 16 | 0 << 8 | H, F << 16 | 0 << 8 | H, 0 << 16 | H << 8 | H, F << 16 | H << 8 | H,   //  4 blue, purple, cyan, pink
    F << 16 | 0 << 8 | H, F << 16 | F << 8 | H, F << 16 | F << 8 | 0, F << 16 | F << 8 | F,   //  8 purple, pastel yellow, bright yellow, bright white
    F << 16 | 0 << 8 | 0, F << 16 | 0 << 8 | F, F << 16 | H << 8 | 0, F << 16 | H << 8 | F,   // 12 bright red, bright magenta, orange, pastel magenta
    0 << 16 | 0 << 8 | H, 0 << 16 | F << 8 | H, 0 << 16 | F << 8 | 0, 0 << 16 | F << 8 | F,   // 16 blue, sea green, bright green, bright cyan
    0 << 16 | 0 << 8 | 0, 0 << 16 | 0 << 8 | F, 0 << 16 | H << 8 | 0, 0 << 16 | H << 8 | F,   // 20 black, bright blue, green, sky blue
    H << 16 | 0 << 8 | H, H << 16 | F << 8 | H, H << 16 | F << 8 | 0, H << 16 | F << 8 | F,   // 24 magenta, pastel green, lime, pastel cyan
    H << 16 | 0 << 8 | 0, H << 16 | 0 << 8 | F, H << 16 | H << 8 | 0, H << 16 | H << 8 | F,   // 28 red, mauve, yellow, pastel blue
};
#undef H
#undef F
static inline uint32_t cv_rgb(unsigned cv) {
    if (cv & 0x1000) return ga_rgb[cv & 31];
    return (uint32_t)((cv >> 4 & 15) * 17u) << 16 | (uint32_t)((cv >> 8 & 15) * 17u) << 8 | (uint32_t)((cv & 15) * 17u);
}

// The 6128's RAM banking (&7Fxx, %11xxxccc): for each configuration, which 16K block each quarter
// of the Z80's 64K is; 0-3 the base 64K (the screen's), 4-7 the second 64K (not on the screen)
static const uint8_t bank_map[8][4] = {
    { 0, 1, 2, 3 }, { 0, 1, 2, 7 }, { 4, 5, 6, 7 }, { 0, 3, 2, 7 },
    { 0, 4, 2, 3 }, { 0, 5, 2, 3 }, { 0, 6, 2, 3 }, { 0, 7, 2, 3 },
};
// The Plus's ASIC: these 15 to the CRTC's select port (&BCxx), then &EE, unlock it (another
// last byte locks it)
static const uint8_t unlock_seq[15] = { 0x00, 0xFF, 0x77, 0xB3, 0x51, 0xA8, 0xD4, 0x62,
                                        0x39, 0x9C, 0x46, 0x2B, 0x15, 0x8A, 0xCD };

// A screen byte's dots (mode 2: bit 7 first): mode 1 4 pens of 2 bits (dot i
// = bits 7-i and 3-i), mode 0 2 pens of 4 bits (left: bits 7 3 5 1, right: 6 2 4 0)
static uint8_t m1_lut[256], m0_lut[256];
static void luts(void) {
    for (unsigned b = 0; b < 256; b++) {
        unsigned p1 = 0;
        for (int i = 0; i < 4; i++) p1 |= ((b >> (7 - i) & 1) | (b >> (3 - i) & 1) << 1) << (2 * i);
        const unsigned l = (b >> 7 & 1) | (b >> 3 & 1) << 1 | (b >> 5 & 1) << 2 | (b >> 1 & 1) << 3;
        const unsigned r = (b >> 6 & 1) | (b >> 2 & 1) << 1 | (b >> 4 & 1) << 2 | (b & 1) << 3;
        m1_lut[b] = (uint8_t)p1; m0_lut[b] = (uint8_t)(l | r << 4);
    }
}

// ---------------------------------------------------------------- the frame store
// A line: 48 characters from HCAP0 after its HSYNC started (the monitor's line), each the two
// screen bytes and what the Gate Array put out for it (kind: 0 the bytes, 1 the border, 2 black),
// and its colour changes (ev0, nev: in the frame's list). Those are the picture's 768 dots, from
// the end of the usual HSYNC (14 characters): the CPC's usual screen is in the middle (64 dots of
// border each side). Line 0 is VWIN lines after the VSYNC starts.
#define NCH   48
#define HCAP0 14
#define VWIN  28
#define K_DISP 0u
#define K_BORDER 1u
#define K_BLACK 2u
typedef struct { uint8_t data[2 * NCH]; uint8_t kind[(NCH + 3) / 4]; uint16_t ev0, nev; } cv_line_t;
typedef struct {
    uint16_t init_cv[17];                       // the pens and mode at line 0's start
    uint8_t init_mode, pad;
    uint16_t nlines, nev;                       // lines recorded; colour changes in ev
    cv_line_t line[CPCVID_H];
    uint32_t ev[];                              // k (0-48) | dot << 6 | pen (17 = the mode) << 10 | value << 15
} cv_frame_t;
#define EV_MODE 17u
// The Gate Array puts out a character's dots PIPE characters after the CRTC addressed it: a colour
// change made while the CRTC is on character n shows on the dots of character n - PIPE
#define PIPE 1

static uint8_t *store;
static uint32_t frame_bytes, ev_max;
static volatile uint32_t mid;                   // the newest whole frame: index | FRESH
#define FRESH 0x80u
static int wr_i, rd_i;                          // recording (core 1) / shown (the renderer)
static cv_frame_t *frame(int i) { return (cv_frame_t *)(void *)(store + (uint32_t)i * frame_bytes); }

void cpcvid_set_store(void *mem, uint32_t bytes) {
    store = (uint8_t *)mem;
    frame_bytes = store ? (bytes / 3) & ~3u : 0;
    ev_max = frame_bytes > sizeof(cv_frame_t) ? (frame_bytes - (uint32_t)sizeof(cv_frame_t)) / 4u : 0;
    if (ev_max > 65535) ev_max = 65535;
    for (int i = 0; store && i < 3; i++) { frame(i)->nlines = 0; frame(i)->nev = 0; }
    wr_i = 0; rd_i = 2; mid = 1;
}

// ---------------------------------------------------------------- the model
// One character (a microsecond) at a time, in the CRTC's counters, the Gate Array's mode and
// blanking, and the monitor's line and frame (from the syncs).
static int64_t mt;                              // the model's time: the next character (us)
static unsigned hcc, vcc, vlc, vtac;            // C0, C4, C9, the adjust lines
static bool in_adjust, hdisp, vdisp, hsync, vsync;
static unsigned hs_count, vs_lines, vblack;     // the HSYNC's characters, the VSYNC's lines, the GA's VSYNC black
static unsigned ma_row, ma_next;                // the row's start address; the next row's (latched at C0 = R1)
static bool have_next;
static uint8_t mode;                            // the Gate Array's mode in effect
static unsigned hs_age;                         // characters since the HSYNC started (the monitor's line)
static int line_vs;                             // the monitor's lines since the VSYNC started
static int64_t hsync_end_mt;                    // the first character after the last HSYNC
static cv_frame_t *cap_f;                       // the frame being recorded (or none)
static cv_line_t *cap_line;                     // its line now (or none)
static unsigned lsi;                            // lines started since the last /INT

static inline unsigned hsw(void) {
    const unsigned w = crtc[3] & 15;
    return (w == 0 && cpcvid_crtc == 2) ? 16 : w;
}
static inline unsigned vsw(void) {
    if (cpcvid_crtc == 0) { const unsigned w = crtc[3] >> 4; return w ? w : 16; }
    return 16;
}
static inline unsigned start_addr(void) { return ((unsigned)(crtc[12] & 0x3F) << 8 | crtc[13]) & 0x3FFF; }

static unsigned edges_now, edges_was, edges_for[2];   // the edges this frame used and the one before (cpcvid_edges: both); the frames each bit stays on
static void CV_HOT(line_done)(void) {           // the line recorded: does the screen reach past the middle?
    if (!cap_line) return;
    const unsigned l = cap_line->kind[0], r = cap_line->kind[NCH / 4 - 1];   // (four characters: 64 dots each side)
    const unsigned sl = ~(l | l >> 1) & 0x55u, sr = ~(r | r >> 1) & 0x55u;   // (a bit for each that is K_DISP)
    if ((sl & 0x05u) || (sr & 0x50u)) edges_now |= 1;       // the outer two (24 dots are past the 720)
    if (sl || sr) edges_now |= 2;
    const int y = (int)(cap_line - cap_f->line);
    if (y < (CPCVID_H - 240) / 2 || y >= (CPCVID_H + 240) / 2) {
        const unsigned m = cap_line->kind[NCH / 8];         // (the middle of the line)
        if (~(m | m >> 1) & 0x55u) edges_now |= 2;
    }
}
static void CV_HOT(frame_begin)(void) {
    cap_f = NULL; cap_line = NULL; edges_now = 0;
    if (!cpcvid_recording || !store) return;
    cap_f = frame(wr_i);
    for (int i = 0; i < 17; i++) cap_f->init_cv[i] = pen_cv[i];
    cap_f->init_mode = mode;
    cap_f->nlines = 0; cap_f->nev = 0;
}
static void CV_HOT(frame_end)(void) {           // the frame recorded: the newest
    if (cap_f && cap_f->nlines) {
        cpcvid_stats.frames++;
        line_done();
        unsigned e = 0;
        for (unsigned b = 0; b < 2; b++) {
            if ((edges_now & edges_was) >> b & 1) edges_for[b] = 100;
            if (edges_for[b]) { edges_for[b]--; e |= 1u << b; }
        }
        cpcvid_edges = (uint8_t)e;
        edges_was = edges_now;
        const uint32_t old = __atomic_exchange_n(&mid, (uint32_t)wr_i | FRESH, __ATOMIC_ACQ_REL);
        wr_i = (int)(old & 3);
    }
    cap_f = NULL; cap_line = NULL;
}

static void CV_HOT(vsync_start)(void) {
    vsync = true; vs_lines = 0; vblack = 26;    // (the Gate Array blacks out 26 lines)
    frame_end();
    line_vs = 0;
    frame_begin();
}

static void CV_HOT(line_begin)(void) {          // the HSYNC started: the monitor's next line
    line_done();
    hs_age = 0;
    line_vs++;
    if (line_vs > 600) {                        // no VSYNC: the monitor's own frame
        frame_end(); line_vs = 0; frame_begin();
    }
    cap_line = NULL;
    const int y = line_vs - VWIN;
    if (!cap_f || y < 0 || y >= CPCVID_H) return;
    if (!cpcvid_recording) { cap_f = NULL; return; }
    cap_line = &cap_f->line[y];
    memset(cap_line->kind, 0xAA, sizeof cap_line->kind);   // black until drawn
    cap_line->ev0 = cap_f->nev; cap_line->nev = 0;
    cap_f->nlines = (uint16_t)(y + 1);
}

// A colour or mode change now: from the given dot of this character on
static void CV_HOT(add_event)(unsigned pen, unsigned value, unsigned dot) {
    if (!cap_f) return;
    const int y = line_vs - VWIN;
    if (y < 0) {                                // before the first line: its starting state
        if (pen == EV_MODE) cap_f->init_mode = (uint8_t)value; else cap_f->init_cv[pen] = (uint16_t)value;
        return;
    }
    if (!cap_line) return;
    int k = (int)hs_age - HCAP0 - PIPE;         // (shown against the bytes fetched PIPE characters before)
    if (k < 0) { k = 0; dot = 0; }
    if (k >= NCH) { k = NCH; dot = 0; }
    if (cap_f->nev >= ev_max) { cpcvid_stats.ev_full++; return; }
    cap_f->ev[cap_f->nev++] = (uint32_t)k | dot << 6 | pen << 10 | value << 15;
    cap_line->nev++;
}

static void CV_HOT(hsync_end)(void) {
    hsync = false;
    hsync_end_mt = mt;                          // (the next character: the first after it)
    if (vblack) vblack--;
    if (mode != ga_mode_req) { mode = ga_mode_req; add_event(EV_MODE, mode, 0); }   // the Gate Array takes the mode at its HSYNC's end (6 us, or the CRTC's if sooner)
}

static void CV_HOT(line_end)(void) {            // C0 = R0: the next character starts a line
    hcc = 0;
    lsi++;
    if (vsync && ++vs_lines >= vsw()) vsync = false;
    bool new_frame = false, new_row = false;
    if (in_adjust) {
        if (++vtac >= (unsigned)(crtc[5] & 31)) new_frame = true;
        else vlc = (vlc + 1) & 31;
    } else if (vlc == (unsigned)(crtc[9] & 31)) {
        vlc = 0;
        if (have_next) { ma_row = ma_next; have_next = false; }
        if (vcc == (unsigned)(crtc[4] & 0x7F)) {
            if (crtc[5] & 31) { in_adjust = true; vtac = 0; }
            else new_frame = true;
        } else { vcc = (vcc + 1) & 0x7F; new_row = true; }
    } else vlc = (vlc + 1) & 31;
    if (new_frame) {
        vcc = 0; vlc = 0; in_adjust = false; ma_row = start_addr(); have_next = false;
        vdisp = crtc[6] != 0; new_row = true;
    } else if (cpcvid_crtc == 1 && vcc == 0 && !in_adjust) ma_row = start_addr();   // (the UM6845R, every line of row 0)
    if (new_row) {
        if (vcc == (unsigned)(crtc[6] & 0x7F)) vdisp = false;
        if (vcc == (unsigned)(crtc[7] & 0x7F) && !vsync) vsync_start();
    }
    hdisp = crtc[1] != 0;
}

static void CV_HOT(step)(void) {
    // this character, as the monitor gets it
    if (cap_line && cpcvid_recording) {
        const unsigned k = hs_age - HCAP0;
        if (k < NCH) {
            unsigned kind;
            if (hsync || vblack) kind = K_BLACK;
            else if (hdisp && vdisp) {
                kind = K_DISP;
                const unsigned ma = (ma_row + hcc) & 0x3FFF;
                const unsigned a = (ma & 0x3000) << 2 | (vlc & 7) << 11 | (ma & 0x3FF) << 1;
                cap_line->data[2 * k] = ram[a];
                cap_line->data[2 * k + 1] = ram[a + 1];
            } else kind = K_BORDER;
            uint8_t *kb = &cap_line->kind[k >> 2];
            const unsigned sh = 2 * (k & 3);
            *kb = (uint8_t)((*kb & ~(3u << sh)) | kind << sh);
        }
    }
    hs_age++;
    mt++;
    // the CRTC: the end of this character
    if (hsync) {
        ++hs_count;
        if (hs_count == 6 && mode != ga_mode_req) { mode = ga_mode_req; add_event(EV_MODE, mode, 0); }   // (the Gate Array's own HSYNC: 6 us)
        if (hs_count >= hsw()) hsync_end();
    }
    if (hcc == crtc[0]) line_end();
    else hcc = (hcc + 1) & 0xFF;
    if (hcc == crtc[1]) {                       // C0 = R1: the border from this one
        hdisp = false;
        if (vlc == (unsigned)(crtc[9] & 31) || in_adjust) { ma_next = (ma_row + hcc) & 0x3FFF; have_next = true; }
    }
    // the next one
    if (!hsync && hcc == crtc[2] && hsw()) { hsync = true; hs_count = 0; line_begin(); }
    else if (hs_age >= 96) line_begin();        // no HSYNC: the monitor runs a line itself
}

// ---------------------------------------------------------------- the card's clock and the CPC's
// The CPC's time, in microseconds x 2^24, from a card tick: tb_u0 at tb_t0, tb_rate a tick (x 2^32).
// The memory writes keep it: they sit at one place in the CPC's microsecond (the Gate Array's
// waits), held at its middle. Each other kind of event has its own place, learnt (ph[]).
#define RATE_NOM ((int64_t)(((uint64_t)1000000u << 32) / CPCVID_TICK_HZ))
enum { E_MEM, E_IO, E_INT, E_PPI, E_RUN };
static int64_t tb_u0, tb_rate = RATE_NOM;
static uint32_t tb_t0;
static int32_t ph[E_RUN];                       // where in the microsecond each kind falls (x 2^24)
static int64_t off;                             // the model's time less the CPC's
static uint32_t mem_t, acc_t;                   // the last memory write; the rate's window
static int64_t acc_corr;                        // the phase corrections in the window
static bool have_mem;
static int64_t last_int_mt = -1000000000;       // the last /INT (the model's time)
static bool ppi_v;                              // the last PPI read's VSYNC
static int64_t ppi_mt;

static int64_t CV_HOT(event_us)(uint32_t t, int kind) {
    tb_u0 += ((int64_t)(int32_t)(t - tb_t0) * tb_rate) >> 8;
    tb_t0 = t;
    const int32_t fr = (int32_t)(tb_u0 & 0xFFFFFF);
    if (kind == E_MEM) {
        const int32_t r = fr - 0x800000;
        const uint32_t dt = t - mem_t;
        mem_t = t;
        if (!have_mem) { have_mem = true; acc_t = t; acc_corr = 0; tb_u0 -= r; return tb_u0; }
        const int32_t c = dt > CPCVID_TICK_HZ / 5000u ? r / 4 : r / 32;   // (a long gap: a bigger step)
        tb_u0 -= c;
        acc_corr += c;
        const uint32_t win = t - acc_t;
        if (win >= CPCVID_TICK_HZ / 2) {        // half a second: the drift it took, into the rate
            tb_rate -= ((acc_corr << 8) / (int64_t)win) / 2;
            const int64_t lim = RATE_NOM / 2000;    // (500 ppm)
            if (tb_rate > RATE_NOM + lim) tb_rate = RATE_NOM + lim;
            if (tb_rate < RATE_NOM - lim) tb_rate = RATE_NOM - lim;
            cpcvid_stats.ppm = (int32_t)((tb_rate - RATE_NOM) * 1000000 / RATE_NOM);
            acc_t = t; acc_corr = 0;
        }
    } else if (kind != E_RUN) {
        const int32_t d = (int32_t)((uint32_t)(fr - ph[kind]) << 8) >> 8;   // -0.5 .. 0.5 us
        ph[kind] = (ph[kind] + d / 8) & 0xFFFFFF;
    }
    return tb_u0;
}
static inline int64_t event_mt(int64_t e, int kind) {
    const int32_t p = kind == E_MEM || kind == E_RUN ? 0x800000 : ph[kind];
    return ((e - p + 0x800000) >> 24) + off;
}

static void CV_HOT(advance_to)(int64_t to) {
    int64_t n = to - mt;
    if (n <= 0) { if (n < 0) cpcvid_stats.late++; return; }
    if (n > 1000000) { cpcvid_stats.lost++; mt = to - 64; n = 64; }   // over a second: the model jumps
    while (n--) step();
}

// The Gate Array raised /INT: a microsecond after an HSYNC ended
void cpcvid_int(uint32_t t) {
    advance_to(event_mt(event_us(t, E_INT), E_INT));
    cpcvid_stats.ints++;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_UB_DBG"); dbg = e ? atoi(e) : 0; }
      if (dbg > 0) { dbg--; printf("[dbg] model INT mt=%lld hcc=%u vcc=%u vlc=%u hsync_end_mt=%lld\n", (long long)mt, hcc, vcc, vlc, (long long)hsync_end_mt); } }
#endif
    const int64_t L = (int64_t)crtc[0] + 1;
    int64_t d = (mt - (hsync_end_mt + 1)) % L;  // the model's HSYNC end against the CPC's
    if (d < 0) d += L;
    if (d > L / 2) d -= L;
    if ((cpcvid_stats.locked & 1) && d >= -2 && d <= 2) {
        if (d) { off -= d; cpcvid_stats.int_moves++; }
    } else {                                    // the model put where the CPC is: an HSYNC just ended
        const unsigned w = hsw();
        hcc = ((unsigned)crtc[2] + w + 1) % (unsigned)L;
        hsync = false; hs_age = w + 1;
        hdisp = hcc < crtc[1];
        hsync_end_mt = mt - 1;
        cpcvid_stats.int_moves++;
        cpcvid_stats.locked |= 1;
    }
    last_int_mt = mt; lsi = 0;
}

// The model's frame put n lines after the VSYNC started (its line now; the start at row R7)
static void set_frame(unsigned n) {
    const unsigned r9 = (unsigned)(crtc[9] & 31) + 1u, rows = n / r9;
    vcc = ((unsigned)crtc[7] + rows) & 0x7F; vlc = n % r9; in_adjust = false; have_next = false;
    ma_row = (start_addr() + vcc * crtc[1]) & 0x3FFF;
    vdisp = vcc < (unsigned)(crtc[6] & 0x7F);
    vsync = n < vsw(); vs_lines = n;
    vblack = n < 26 ? 26 - n : 0;
    cap_f = NULL; cap_line = NULL;              // (this frame is not whole: the next VSYNC starts one)
    line_vs = (int)n + ((int)hs_age <= (int)crtc[0] - (int)crtc[2] ? 1 : 0);   // (past this line's HSYNC start: one more)
}

// A read of the PPI's port B: bit 0 is the CRTC's VSYNC
void cpcvid_ppi(uint8_t b, uint32_t t) {
    advance_to(event_mt(event_us(t, E_PPI), E_PPI));
    const bool v = b & 1;
    if (v) {
        int n = -1;                             // lines since the CPC's VSYNC started
        if (lsi <= 13 && mt - last_int_mt < 14 * 64) n = 1 + (int)lsi;   // the /INT two HSYNCs into it
        else if (!ppi_v && mt - ppi_mt < 64) n = 0;                      // a wait for it: it just started
        if (n >= 0) {
            if (!vsync || vs_lines != (unsigned)n) { set_frame((unsigned)n); cpcvid_stats.vsync_moves++; }
            cpcvid_stats.locked |= 2;
        }
    } else if (vsync) cpcvid_stats.locked &= (uint8_t)~2u;
    ppi_v = v; ppi_mt = mt;
}

void CV_HOT(cpcvid_run)(uint32_t t) { advance_to(event_mt(event_us(t, E_RUN), E_RUN)); }

// ---------------------------------------------------------------- the CPC's writes
static uint16_t rgb12_cv(int pen) {             // a Plus palette entry: %RRRRBBBB, %0000GGGG
    const unsigned lo = asic_pal[2 * pen], hi = asic_pal[2 * pen + 1];
    return (uint16_t)((hi & 15) << 8 | (lo >> 4) << 4 | (lo & 15));
}

// Where in its character a write's colour change starts (dots), as the Gate Array takes it
#define DOT_IO  7
#define DOT_MEM 0

void CV_HOT(cpcvid_write)(uint16_t addr, uint8_t data, bool io, uint32_t t) {
    advance_to(event_mt(event_us(t, io ? E_IO : E_MEM), io ? E_IO : E_MEM));
    if (!io) {
        if (asic_unlocked && (asic_rmr2 & 0x18) == 0x18 && (addr & 0xC000) == 0x4000) {   // the ASIC's registers
            const unsigned o = addr - 0x6400u;
            if (o < 64) {
                asic_pal[o] = data;
                if (o < 34) { const int p = (int)(o >> 1); pen_cv[p] = rgb12_cv(p); add_event((unsigned)p, pen_cv[p], DOT_MEM); }
            }
            return;
        }
        const unsigned b = bank_map[ga_ram][addr >> 14];
        if (b < 4) ram[b << 14 | (addr & 0x3FFF)] = data;
        return;
    }
    if (!(addr & 0x8000) && (addr & 0x4000)) {  // the Gate Array (A15 = 0, A14 = 1)
        switch (data >> 6) {
        case 0: ga_pen = (data & 0x10) ? 16 : (data & 0x0F); break;
        case 1: pen_cv[ga_pen] = (uint16_t)(0x1000 | (data & 0x1F)); add_event(ga_pen, pen_cv[ga_pen], DOT_IO);
#if !(defined(UB_DEVICE) && UB_DEVICE)
            { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_UB_DBGIO"); dbg = e ? atoi(e) : 0; }
              if (dbg > 0) { dbg--; printf(" model mt=%lld hcc=%u vcc=%u vlc=%u hs_age=%u line_vs=%d", (long long)mt, hcc, vcc, vlc, hs_age, line_vs); puts(""); } }
#endif
            break;
        case 2:
            if (asic_unlocked && (data & 0x20)) asic_rmr2 = data;   // the Plus's RMR2
            else { ga_mode_req = data & 3; cpcvid_ga_rom = data; }
            break;
        default: cpcvid_ga_ram = data; ga_ram = cpcvid_no_banks ? 0 : data & 7; break;   // (a 464 has no banking: these do nothing there)
        }
    }
    if (!(addr & 0x4000)) {                     // the CRTC (A14 = 0): A9 A8 = 00 select, 01 write
        const unsigned f = (addr >> 8) & 3;
        if (f == 0) {
            crtc_sel = data & 31;
            if (unlock_at == 15) {              // the 15 before matched: this one decides
                asic_unlocked = data == 0xEE;
                unlock_at = 0;
            } else if (data == unlock_seq[unlock_at]) unlock_at++;
            else unlock_at = data == 0x00 ? 1 : 0;
        } else if (f == 1 && crtc_sel < 18) {
            crtc[crtc_sel] = data;
            if (crtc_sel == 7 && !vsync && vcc == (unsigned)(data & 0x7F)) vsync_start();   // (R7 = C4 now: at once)
        }
    }
}

// ---------------------------------------------------------------- start
void cpcvid_reset(void) {
    ram = hal_card_memory() + CPCVID_MEM;
    luts();
    static const uint8_t crtc0[18] = { 63, 40, 46, 0x8E, 38, 0, 25, 30, 0, 7, 0, 0, 0x30, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 18; i++) crtc[i] = crtc0[i];
    crtc_sel = 0;
    ga_pen = 0; ga_mode_req = 1; ga_ram = 0; mode = 1;
    cpcvid_ga_rom = 0x81; cpcvid_ga_ram = 0xC0;
    edges_for[0] = edges_for[1] = 0;
    for (int i = 0; i < 17; i++) pen_cv[i] = 0x1014;    // (black)
    asic_unlocked = false; asic_rmr2 = 0; unlock_at = 0;
    cpcvid_auto = cpcvid_start == 2;
    cpcvid_screen = cpcvid_start != 0;               // the HDMI output: as set (|CFG,2); first the V9990's, black until its display is on, as a real V9990
}

void cpcvid_init(void) {
    cpcvid_reset();
    memset(ram, 0, 65536);
    hcc = vcc = vlc = vtac = 0; in_adjust = false; hdisp = vdisp = true; hsync = vsync = false;
    hs_count = vs_lines = vblack = 0; ma_row = start_addr(); have_next = false;
    hs_age = 0; line_vs = 0; hsync_end_mt = 0; mt = 0; off = 0;
    tb_u0 = 0; tb_t0 = 0; tb_rate = RATE_NOM; have_mem = false;
    for (int k = 0; k < E_RUN; k++) ph[k] = 0x800000;
    cap_f = NULL; cap_line = NULL;
    memset(&cpcvid_stats, 0, sizeof cpcvid_stats);
}

// ---------------------------------------------------------------- the picture
static int r_y = 1 << 30;                       // the last line drawn
static int r_next;                              // the next line whose changes are to come
static const cv_frame_t *rf;                    // the frame shown
static uint32_t r_rgb[17];
static uint8_t r_mode;

static void CV_HOT(apply_ev)(uint32_t e) {
    const unsigned pen = e >> 10 & 31, v = e >> 15;
    if (pen == EV_MODE) r_mode = (uint8_t)(v & 3);
    else if (pen < 17) r_rgb[pen] = cv_rgb(v);
}

// A character's 16 dots from its bytes, in the mode and pens now
static void CV_HOT(char_dots)(unsigned kind, unsigned b0, unsigned b1, uint32_t *q) {
    if (kind != K_DISP) {
        const uint32_t v = kind == K_BORDER ? r_rgb[16] : 0;
        for (int i = 0; i < 16; i++) q[i] = v;
        return;
    }
    const uint32_t *pen = r_rgb;
    if (r_mode == 2) {
        for (int k = 0; k < 8; k++) { q[k] = pen[b0 >> (7 - k) & 1]; q[8 + k] = pen[b1 >> (7 - k) & 1]; }
    } else if (r_mode == 1) {
        const unsigned a = m1_lut[b0], b = m1_lut[b1];   // 4 pens of 2 bits each
        uint32_t v;
        v = pen[a & 3];      q[0] = v;  q[1] = v;
        v = pen[a >> 2 & 3]; q[2] = v;  q[3] = v;
        v = pen[a >> 4 & 3]; q[4] = v;  q[5] = v;
        v = pen[a >> 6];     q[6] = v;  q[7] = v;
        v = pen[b & 3];      q[8] = v;  q[9] = v;
        v = pen[b >> 2 & 3]; q[10] = v; q[11] = v;
        v = pen[b >> 4 & 3]; q[12] = v; q[13] = v;
        v = pen[b >> 6];     q[14] = v; q[15] = v;
    } else {                                    // mode 0 (mode 3: the same dots, pens 0-3)
        const unsigned m = r_mode == 3 ? 0x33 : 0xFF;
        const unsigned a = m0_lut[b0] & m, b = m0_lut[b1] & m;   // 2 pens of 4 bits each
        uint32_t v;
        v = pen[a & 15]; q[0] = v;  q[1] = v;  q[2] = v;  q[3] = v;
        v = pen[a >> 4]; q[4] = v;  q[5] = v;  q[6] = v;  q[7] = v;
        v = pen[b & 15]; q[8] = v;  q[9] = v;  q[10] = v; q[11] = v;
        v = pen[b >> 4]; q[12] = v; q[13] = v; q[14] = v; q[15] = v;
    }
}

static void CV_HOT(line_events)(int y) {        // a line not drawn: its changes only
    if (!rf || y >= rf->nlines) return;
    const cv_line_t *L = &rf->line[y];
    for (unsigned i = 0; i < L->nev; i++) apply_ev(rf->ev[L->ev0 + i]);
}

void CV_HOT(cpcvid_render_line)(int y, uint32_t *out, int x0, int w) {
    if (y <= r_y) {                             // a new picture: the newest whole frame
        if (store && (mid & FRESH)) rd_i = (int)(__atomic_exchange_n(&mid, (uint32_t)rd_i, __ATOMIC_ACQ_REL) & 3);
        rf = store ? frame(rd_i) : NULL;
        if (rf && !rf->nlines) rf = NULL;
        if (rf) { for (int i = 0; i < 17; i++) r_rgb[i] = cv_rgb(rf->init_cv[i]); r_mode = rf->init_mode; }
        r_next = 0;
    }
    r_y = y;
    while (r_next < y) line_events(r_next++);
    r_next = y + 1;
    if (!rf || y >= rf->nlines) { for (int i = 0; i < w; i++) out[i] = 0; return; }
    const cv_line_t *L = &rf->line[y];
    const uint32_t *ev = rf->ev + L->ev0;
    unsigned ne = L->nev, ei = 0;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_UB_DBGLINE"); dbg = e ? atoi(e) : -2; }
      if (dbg == y) { printf("[dbg] line %d: %u events:", y, ne); for (unsigned i = 0; i < ne; i++) printf(" k%u.d%u.p%u", ev[i] & 63, ev[i] >> 6 & 15, ev[i] >> 10 & 31); puts(""); } }
#endif
    uint32_t px[16], px2[16];
    const int first = x0, last = first + w;   // the line's dots wanted
    for (int k = 0; k < NCH; k++) {
        const int c0 = 16 * k;
        const unsigned kind = L->kind[k >> 2] >> (2 * (k & 3)) & 3;
        const bool wanted = c0 + 16 > first && c0 < last;
        if (wanted) char_dots(kind, L->data[2 * k], L->data[2 * k + 1], px);
        while (ei < ne && (int)(ev[ei] & 63) == k) {   // changes in it: from their dot on
            const unsigned dot = ev[ei] >> 6 & 15;
            apply_ev(ev[ei++]);
            if (wanted) {
                char_dots(kind, L->data[2 * k], L->data[2 * k + 1], px2);
                for (unsigned i = dot; i < 16; i++) px[i] = px2[i];
            }
        }
        if (!wanted) continue;
        for (int i = 0; i < 16; i++) {
            const int o = c0 + i - first;
            if (o >= 0 && o < w) out[o] = px[i];
        }
    }
    while (ei < ne) apply_ev(ev[ei++]);         // (after the line's end)
}

// ---------------------------------------------------------------- the console's test picture
// As a CPC would set it: Gate Array inks, mode 1, bytes at &C000 (the firmware's screen): four bars
// of pens 0-3, a grid of pen 3 every 8 lines and 4 bytes. All at time t (core 1).
volatile uint8_t cpcvid_test_req;
static void test_overscan(uint32_t t) {         // 48 characters x 34 rows, 32K from &4000: a frame on its outermost dots, a grid inside
    static const uint8_t regs[6][2] = { { 1, 48 }, { 2, 50 }, { 6, 34 }, { 7, 35 }, { 12, 0x1C }, { 13, 0 } };
    for (int i = 0; i < 6; i++) { cpcvid_write(0xBC00, regs[i][0], true, t); cpcvid_write(0xBD00, regs[i][1], true, t); }
    for (int y = 0; y < 272; y++)
        for (int x = 0; x < 96; x++) {
            uint8_t b = y % 8 == 0 ? 0xF0 : x % 4 == 0 ? 0x80 : 0;                 // a pen 1 grid
            if (y < 2 || y > 269) b = 0xFF;                                         // the frame, pen 3
            else if (x == 0) b |= 0x88;
            else if (x == 95) b |= 0x11;
            const unsigned ma = 0x1C00u + (unsigned)(y / 8 * 48 + x / 2);
            cpcvid_write((uint16_t)((ma & 0x3000) << 2 | (unsigned)(y & 7) << 11 | (ma & 0x3FF) << 1 | (x & 1)), b, false, t);
        }
}
static void test_bar(int x, uint8_t b, uint32_t t) {
    for (int y = 0; y < 200; y++) cpcvid_write((uint16_t)(0xC000 + (y / 8) * 80 + (y % 8) * 0x800 + x), b, false, t);
}
static void test_move(uint32_t t) {             // (just after the model's VSYNC: a frame has the bar in one place only)
    static uint32_t at;
    static int x;
    if (cpcvid_stats.frames == at) return;
    at = cpcvid_stats.frames;
    test_bar(x, x >= 60 ? 0xFF : x >= 40 ? 0x0F : x >= 20 ? 0xF0 : 0, t);
    x = (x + 1) % 80;
    test_bar(x, x >= 60 ? 0 : 0xFF, t);
}
void cpcvid_test_picture(int which, uint32_t t) {
    if (which == 3) { test_move(t); return; }
    static const uint8_t inks[5] = { 0x44, 0x4A, 0x53, 0x4C, 0x55 };   // blue, bright yellow, bright cyan, bright red; border bright blue
    for (int p = 0; p < 5; p++) {
        cpcvid_write(0x7F00, (uint8_t)(p < 4 ? p : 0x10), true, t);   // select the pen (the border)
        cpcvid_write(0x7F00, inks[p], true, t);
    }
    cpcvid_write(0x7F00, 0x8D, true, t);    // mode 1
    if (which == 2) { test_overscan(t); return; }
    static const uint8_t usual[6][2] = { { 1, 40 }, { 2, 46 }, { 6, 25 }, { 7, 30 }, { 12, 0x30 }, { 13, 0 } };
    for (int i = 0; i < 6; i++) { cpcvid_write(0xBC00, usual[i][0], true, t); cpcvid_write(0xBD00, usual[i][1], true, t); }
    static const uint8_t pen_byte[4] = { 0x00, 0xF0, 0x0F, 0xFF };   // 4 dots of pen n (mode 1)
    for (int y = 0; y < 200; y++)
        for (int x = 0; x < 80; x++) {
            const uint8_t b = (y % 8 == 0 || x % 4 == 0) ? 0xFF : pen_byte[x / 20];
            cpcvid_write((uint16_t)(0xC000 + (y / 8) * 80 + (y % 8) * 0x800 + x), b, false, t);
        }
}
