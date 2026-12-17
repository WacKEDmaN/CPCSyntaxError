// splash.c - the HDMI start-up screen (splash.h). Drawn a row at a time in place of the V9990's
// picture (v9990_render_row), so the card's DVI and the emulator's HDMI view both show it.
//
// From power-on or a CPC reset (splash_restart; the card's clock): 1.2 s of the dark background, then the mascot runs across from the left at the
// logo's height (six frames, 70 ms each), the logo appearing behind him with speed streaks
// trailing, and out at the right; the logo stays. The first V9990 write or coprocessor command from
// the CPC ends it (splash_end): the V9990's own picture from then on.
#include <stddef.h>
#include "splash.h"
#include "hal.h"
#include "v9990_port.h"

volatile bool splash_on = true, splash_wanted = true;

static volatile uint32_t t0;                            // us (the card's clock) the screen started at: power-on or the last CPC reset

void splash_restart(void) {                     // the CPC's reset: the start-up screen again, from the start
    t0 = (uint32_t)(hal_now_cycles() / 4);
    splash_on = splash_wanted;
    v9990_touch();
}

void splash_end(void) {
    if (!splash_on) return;
    splash_on = false;
    v9990_touch();                              // (the DVI draws the V9990's picture again)
}

#define FB_ROWS   240
#define LOGO_TOP  80                            // the logo's first row (240 rows, each shown twice)
#define RUN_TOP   (LOGO_TOP + 2)                // the mascot's first row: over the logo's letters
#define T_START   1200000                       // us from the start before the run (the DVI starts, the CPC boots)
#define T_RUN     1900000                       // us to run across (from off the left to off the right)
#define T_FRAME   70000                         // us a frame of the run

static uint32_t frame_t;                        // the time this picture is drawn at (row 0's): us since the start (+1)

static uint8_t back(int row, int x) {           // the background: navy, lighter towards the bottom
    // RGB332 (red 3 bits at the top, green 3, blue 2): blue 1, then with a little green, blended
    // over rows 90-150 by an ordered dither (4 x 4)
    static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    if (row < 90) return 0x01;
    if (row >= 150) return 0x05;
    const int level = (row - 90) * 16 / 60;
    return bayer[(row & 3) * 4 + (x & 3)] < level ? 0x05 : 0x01;
}

// the last picture drawn is the logo alone, at rest: no need to draw it again
bool splash_still(void) { return frame_t >= T_START + T_RUN; }

void splash_row(uint8_t *dst, int width, int row, int rows) {
    (void)rows;
    if (row == 0 || !frame_t) frame_t = (uint32_t)(hal_now_cycles() / 4) - t0 + 1;
    const uint32_t t = frame_t;
    for (int x = 0; x < width; x++) dst[x] = back(row, x);

    // where the mascot is: its left edge, from -w (off the left) to the width (off the right)
    const int w = splash_run_w;
    int cx = -w;
    bool ran = false;
    if (t >= T_START) {
        const uint32_t k = t - T_START;
        if (k >= T_RUN) ran = true;
        else cx = -w + (int)((int64_t)(width + w) * k / T_RUN);
    }
    // the logo: the columns he has passed (all of it once he has gone)
    const int lx = (width - splash_logo_w) / 2;
    const int reveal = ran ? width : cx + w * 3 / 5;
    if (row >= LOGO_TOP && row < LOGO_TOP + splash_logo_h) {
        const uint8_t *s = splash_logo + (row - LOGO_TOP) * splash_logo_w;
        for (int i = 0; i < splash_logo_w; i++) {
            const int x = lx + i;
            if (x >= reveal) break;
            if (x >= 0 && x < width && s[i] != splash_key) dst[x] = s[i];
        }
    }
    if (ran || t < T_START) return;
    // the speed streaks: a few rows of the run, from far behind him up to him, brighter near him
    if (row >= RUN_TOP && row < RUN_TOP + splash_run_h && ((row - RUN_TOP) % 9 == 4)) {
        const int len = 160 + ((row * 37) % 90);
        for (int x = cx - len; x < cx + w / 3; x++) {
            if (x < 0 || x >= width) continue;
            const int d = cx + w / 3 - x;
            if (d < len / 3) dst[x] = 0xFF;                     // white
            else if (d < 2 * len / 3) dst[x] = 0xB7;            // pale blue
            else if ((x & 1) == 0) dst[x] = 0x72;               // a dotted blue tail
        }
    }
    // the mascot
    if (row >= RUN_TOP && row < RUN_TOP + splash_run_h) {
        const int f = (int)((t / T_FRAME) % (uint32_t)splash_run_n);
        const uint8_t *s = splash_run + ((size_t)f * splash_run_h + (size_t)(row - RUN_TOP)) * (size_t)w;
        for (int i = 0; i < w; i++) {
            const int x = cx + i;
            if (x >= 0 && x < width && s[i] != splash_key) dst[x] = s[i];
        }
    }
}
