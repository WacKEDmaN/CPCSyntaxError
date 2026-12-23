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
// The CPC's screen with its border (cpcvid.h: 768 x 288, full overscan) is sent dot for dot, each
// line twice; but at 1280x720 the whole of it fills the height (five lines for two), 960 (shape 0:
// five dots for four) or 1280 (shape 1: five for three) across
static inline int dvi_cpc_width(int o, int s) { return dvi_size(o) == 3 && s != 2 ? (s == 1 ? 1280 : 960) : 0; }
// Two outputs are too small for that. They show the middle of it, dot for dot (720 x 288, 640 x 240:
// the usual screen and some border), until the screen is in the rest too (an overscan one,
// cpcvid_edges): then all of it, at 720x576 15 dots for 16, at 640x480 five for six and five lines
// for three. Shape 2 (exact dots) keeps to the middle.
static inline bool dvi_cpc_fit(int o, int s, unsigned edges) { o = dvi_size(o); return s != 2 && (o == 0 ? edges & 1 : o == 1 ? edges & 2 : 0) != 0; }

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
extern volatile uint32_t dvi_live_us, dvi_live_n, dvi_live_late, dvi_live_slow;   // the rows made live: time, how many, late ones
uint32_t dvi_time_picture(void);        // the console: one whole picture drawn now -> us
// The scan-out interrupt's time (the console's "dvistat": cleared, then read after a second):
// all of it and how many, and the CPC picture's line drawing in it
extern volatile uint32_t dvi_frame_us;   // the last picture's time (us)
extern volatile uint32_t dvi_irq_us, dvi_irq_n, dvi_line_us, dvi_line_n, dvi_frames, dvi_restarts;   // (restarts: the stream lost step)

UB_EXTERN_C_END
