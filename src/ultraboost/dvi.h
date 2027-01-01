// dvi.h - the card's HDMI output (DVI through HSTX, GPIO 12-19): 720x576 at 50 Hz, 640x480 at
// 60 Hz or 800x600 at 60 Hz (|SCREEN's output). It shows the V9990's picture (a 640x240 RGB332
// frame buffer in SRAM, each line twice, centred) or the CPC's own screen (cpcvid.h: drawn a line
// at a time in the scan-out interrupt; 720 x 576, centred at 800x600, its middle at 640x480). Core 0 draws the V9990's frame buffer a line at a time
// (dvi_render_step), at its own pace: the picture can tear.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define DVI_FB_WIDTH  640
#define DVI_FB_HEIGHT 240
// |SCREEN's o: 0 720x576 50 Hz, 1 640x480 60 Hz, 2 800x600 60 Hz, 3 1280x720 50 Hz (the V9990's
// picture twice across and three times down: all of it), 4 the same with a short blanking (267 MHz,
// not 372, on clk_hstx: for wiring that won't carry 3; not every monitor takes it)
// 5 1280x720 at 60 Hz (CEA-861 VIC 4: the same clock as 3, what most monitors know best)
// 6 720x576 at 60 Hz (the usual PC timing: no TV standard has it), 7 is 4 at 60 Hz
#define DVI_OUTPUTS   8
static inline int dvi_size(int o) { return o == 6 ? 0 : o > 3 ? 3 : o; }   // the output whose size it has: 0 720x576, 1 640x480, 2 800x600, 3 1280x720
static inline int dvi_rate(int o) { return o == 0 || o == 3 || o == 4 ? 50 : 60; }
// The same picture at another rate, hz 50 or 60 (|GFX,50 and |GFX,60); 640x480 and 800x600 have 60 only
static inline int dvi_at_rate(int o, int hz) {
    if (dvi_rate(o) == hz || o == 1 || o == 2) return o;
    return o == 0 ? 6 : o == 3 ? 5 : o == 4 ? 7 : o == 5 ? 3 : o == 6 ? 0 : 4;
}

// The V9990's picture (640 x 240 dots, a 4:3 picture) on output o in shape s (|ASPECT): its size there,
// centred in black. 4:3: all the height, at 1280x720 960 x 720 (black at the sides). 16:9: all the
// width, on a 4:3 output a band across the middle. Exact: 640 x 480 everywhere, every dot the same.
// Across, 960 is three dots for two (the middle one their mean: a 320-dot picture's are 3 wide), 720 and
// 800 a dot more every 8 or 4. (The emulator draws by this too.)
static inline void dvi_picture(int o, int s, int *w, int *h) {
    o = dvi_size(o);
    static const unsigned short size[3][2][2] = { { { 720, 576 }, { 720, 432 } }, { { 640, 480 }, { 640, 360 } }, { { 800, 600 }, { 800, 450 } } };
    if (s == 2) { *w = 640; *h = 480; }
    else if (o >= 3) { *w = s == 1 ? 1280 : 960; *h = 720; }
    else { *w = size[o][s][0]; *h = size[o][s][1]; }
}
// The V9990's wide desktop modes (v9990_even: 1 the 512-dot ones with their borders, 2 the 768-dot one and
// 384, twice each): its own dots kept, *src of them a row, and fitted to the output once, evenly, *w across.
// 640 dots for 568 and then 720 for those made some dots wide and some narrow, and 768 lost one in six:
// letters lost their strokes. Its 240 rows are two lines each where that fits (as a 50 Hz television shows
// them: |ASPECT,0 and 2), three at 1280x720; |ASPECT,1 keeps its band.
// 3: the 1024-dot one, without its borders. At 1280x720 dot for dot (or five for four); the smaller outputs have
// fewer dots than it: the row drawer makes the row that wide (dvi_fit1024), src = w.
static inline void dvi_even(int o, int s, int even, int *src, int *w, int *h) {
    dvi_picture(o, s, w, h);
    o = dvi_size(o);
    if (s == 0 && o < 3) *h = 480;
    if (even == 3) { *w = o == 0 ? 720 : o == 1 ? 640 : o == 2 ? 800 : s == 1 ? 1280 : 1024; *src = o == 3 ? 1024 : *w; }
    else if (even == 2) { *src = 768; *w = o == 0 ? 720 : o == 1 ? 640 : o == 2 || s == 2 ? 768 : s == 1 ? 1280 : 960; }
    else if (s == 2 || o == 1) { *src = 640; *w = 640; }
    else { *src = o == 2 || (o == 3 && s == 1) ? 640 : 576; *w = o == 0 ? 720 : o == 2 ? 800 : s == 1 ? 1280 : 960; }
}
// n dots of 15 bits to w: five for four, five for three, two for one, 15 for 16 and five for six (a dot
// made between two is their mean), or as they are. In place if s is d (w <= n), or d + w - n.
static inline __attribute__((always_inline)) void dvi_even_row(uint16_t *d, const uint16_t *s, int n, int w) {
    #define EVEN_MEAN(a, b) (uint16_t)(((a) & (b)) + ((((a) ^ (b)) & 0x7BDEu) >> 1))
    const uint16_t *const e = s + n;
    if (w == n) { if (d != s) for (; s < e; s += 2, d += 2) { const uint32_t v = *(const uint32_t *)s; *(uint32_t *)d = v; } }
    else if (w == 2 * n) for (; s < e; s++, d += 2) { const uint32_t a = *s; d[0] = (uint16_t)a; d[1] = (uint16_t)a; }
    else if (4 * w == 5 * n) for (; s < e; s += 4, d += 5) {     // a b c f -> a b bc c f
        const uint32_t a = s[0], b = s[1], c = s[2], f = s[3];
        d[0] = (uint16_t)a; d[1] = (uint16_t)b; d[2] = EVEN_MEAN(b, c); d[3] = (uint16_t)c; d[4] = (uint16_t)f;
    }
    else if (3 * w == 5 * n) for (; s < e; s += 3, d += 5) {     // a b c -> a aab b bcc c
        const uint32_t a = s[0], b = s[1], c = s[2], ab = EVEN_MEAN(a, b), bc = EVEN_MEAN(b, c);
        d[0] = (uint16_t)a; d[1] = EVEN_MEAN(a, ab); d[2] = (uint16_t)b; d[3] = EVEN_MEAN(bc, c); d[4] = (uint16_t)c;
    }
    else {                                                      // two made one in every 16 (or six)
        const int g = 16 * w == 15 * n ? 14 : 4;
        while (s < e) {
            const uint32_t a = s[0], b = s[1];
            *d++ = EVEN_MEAN(a, b); s += 2;
            for (int i = 0; i < g; i++) *d++ = *s++;
        }
    }
    #undef EVEN_MEAN
}
// 1024 dots of 15 bits to 800, 720 or 640: some dots alone, the rest two made one, their mean, spread evenly; or 1024
static inline __attribute__((always_inline)) void dvi_fit1024(uint16_t *d, const uint16_t *s, int w) {
    const uint16_t *const e = s + 1024;
    #define FIT_1 *d++ = *s++;
    #define FIT_2 { const uint32_t a_ = s[0], b_ = s[1]; *d++ = (uint16_t)((a_ & b_) + (((a_ ^ b_) & 0x7BDEu) >> 1)); s += 2; }
    if (w == 720) while (s < e) {                               // 64 -> 45
        for (int i = 0; i < 5; i++) { FIT_2 FIT_1 FIT_2 FIT_1 FIT_2 FIT_1 FIT_1 }
        for (int i = 0; i < 2; i++) { FIT_2 FIT_1 FIT_2 FIT_1 FIT_1 }
    }
    else if (w == 640) while (s < e) { FIT_2 FIT_1 FIT_2 FIT_1 FIT_2 }   // 8 -> 5
    else if (w == 800) while (s < e) {                          // 32 -> 25
        for (int i = 0; i < 3; i++) { FIT_2 FIT_1 FIT_1 FIT_2 FIT_1 FIT_1 FIT_1 }
        FIT_2 FIT_1 FIT_1 FIT_1
    }
    else for (; s < e; s += 2, d += 2) { uint32_t v; __builtin_memcpy(&v, s, 4); __builtin_memcpy(d, &v, 4); }
    #undef FIT_1
    #undef FIT_2
}
// The CPC's screen with its border (cpcvid.h: 768 x 288, full overscan) is sent dot for dot, each
// line twice; but at 1280x720 the whole of it fills the height (five lines for two), 960 (shape 0:
// five dots for four) or 1280 (shape 1: five for three) across
static inline int dvi_cpc_width(int o, int s) { return dvi_size(o) == 3 && s != 2 ? (s == 1 ? 1280 : 960) : 0; }
// Two outputs are too small for that. They show the middle of it, dot for dot (720 x 288, 640 x 240:
// the usual screen and some border), until the screen is in the rest too (an overscan one,
// cpcvid_edges): then all of it, at 720x576 15 dots for 16, at 640x480 five for six and five lines
// for three. Shape 2 (exact dots) keeps to the middle.
static inline bool dvi_cpc_fit(int o, int s, unsigned edges) { o = dvi_size(o); return s != 2 && (o == 0 ? edges & 1 : o == 1 ? edges & 2 : 0) != 0; }

// Engines (engine.c): the picture's memory given up but for its first 84K, a ring of live rows (dvi_small; is it so by
// now?), and the row drawers' copies in the engine used
extern volatile bool dvi_small, dvi_engine_rows;
uint32_t dvi_row_now(uint32_t *rows);   // the row being fetched for HDMI (a few ahead of the screen), of so many
bool dvi_small_is(void);
#define DVI_ENGINE_FETCH 29696u         // the end of the engine's place, dvi.c's while dvi_engine_rows: the rows' bytes on their way from PSRAM, and their interrupt's stack
#define DVI_LIVE_STACK 3072u
uint32_t dvi_live_stack_used(void);     // the most since the mode last changed (0: no live rows)
extern volatile bool dvi_hold;          // no change of output, shape or kind now (their code is in flash, which is being written: hal_pico.c)
void dvi_init(void);                    // core 0; clk_hstx from the USB PLL (USB elsewhere)
void dvi_render_step(void);             // core 0: draw the next frame-buffer line
void dvi_sound_poll(void);              // core 1: the next HDMI audio packet encoded ahead, when there is room
// The console's "dvitest": a still picture written once and left alone (nothing redraws it), so
// whatever moves on the monitor then is the signal, not the firmware. 0 off, 1 bars and fine
// stripes, 2 plain grey
extern volatile uint8_t dvi_test, dvi_test_label;   // (the label: a digit in the corner, 0 none)
extern const uint16_t dvi_digit[10];    // 3 x 5 dots each, b14 the top left
void dvi_drive(int ma, bool fast);      // the console's "dvidrive": the eight pads' drive and slew
uint32_t dvi_live_check(uint32_t *checked);
bool dvi_sent_row(int row, uint16_t *out);
// Kept by core 1 all the while (dvi_watch, in its loop), so with core 0 at its usual work: the least
// the HSTX's queue held, times it was under 3 words; pictures over 3 us off their length; changes of kind
extern volatile uint32_t dvi_q_min, dvi_q_low, dvi_off, dvi_changes_n, dvi_w_max, dvi_w_min;
void dvi_watch(void);
const char *dvi_kind(void);             // how the picture's colours are kept now
extern volatile uint32_t dvi_live_us, dvi_live_all_us, dvi_live_n, dvi_live_late, dvi_live_slow;   // the rows made live: time, how many, late ones
uint32_t dvi_time_picture(void);        // the console: one whole picture drawn now -> us
// The scan-out interrupt's time (the console's "dvistat": cleared, then read after a second):
// all of it and how many, and the CPC picture's line drawing in it
extern volatile uint32_t dvi_frame_us;   // the last picture's time (us)
extern volatile uint32_t dvi_irq_us, dvi_irq_n, dvi_line_us, dvi_line_n, dvi_frames, dvi_restarts;   // (restarts: the stream lost step)

UB_EXTERN_C_END
