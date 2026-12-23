// splash.c - the HDMI start-up screen (splash.h). Drawn a row at a time in place of the V9990's
// picture (v9990_render_row), so the card's DVI and the emulator's HDMI view both show it.
//
// From power-on or a CPC reset (splash_restart; the card's clock): 1.2 s of black, then the mascot runs across from the left at the
// logo's height (six frames, 70 ms each), the logo appearing behind him with speed streaks
// trailing, and out at the right; the logo stays. The first V9990 write or coprocessor command from
// the CPC ends it (splash_end): the V9990's own picture from then on.
#include <stddef.h>
#include "splash.h"
#include "hal.h"
#include "v9990_port.h"
#include "cpcvid.h"
#include "sound.h"                     // its jingle

volatile bool splash_on = true, splash_wanted = true;

static volatile uint32_t t0;                            // us (the card's clock) the screen started at: power-on or the last CPC reset

void splash_restart(void) {                     // the CPC's reset: the start-up screen again, from the start
    t0 = (uint32_t)(hal_now_cycles() / 4);
    splash_on = splash_wanted;
    v9990_touch();
    if (splash_on) sound_jingle();
}

void splash_end(void) {
    if (!splash_on) return;
    splash_on = false;
    v9990_touch();                              // (the DVI draws the V9990's picture again)
}

#define FB_ROWS   240
#define LOGO_MID  113                           // the logo's middle row (240 rows, each shown twice)
#define T_START   1200000                       // us from the start before the run (the DVI starts, the CPC boots)
#define T_RUN     1900000                       // us to run across (from off the left to off the right)
#define T_FRAME   70000                         // us a frame of the run

static uint32_t frame_t;                        // the time this picture is drawn at (row 0's): us since the start (+1)


// the last picture drawn is the logo alone, at rest: no need to draw it again
bool splash_still(void) { return frame_t >= T_START + T_RUN; }

void splash_row(uint8_t *dst, int width, int row, int rows) {
    (void)rows;
    if (row == 0 || !frame_t) frame_t = (uint32_t)(hal_now_cycles() / 4) - t0 + 1;
    const uint32_t t = frame_t;
    for (int x = 0; x < width; x++) dst[x] = 0;   // black
    // the art for the picture's shape: 16:9 shows the dots a third wider than 4:3 (and exact dots)
    const splash_art_t *const a = &splash_art[cpcvid_shape == 1 ? 1 : 0];
    const int LOGO_TOP = LOGO_MID - a->logo_h / 2, RUN_TOP = LOGO_TOP + 2;

    // where the mascot is: its left edge, from -w (off the left) to the width (off the right)
    const int w = a->run_w;
    int cx = -w;
    bool ran = false;
    if (t >= T_START) {
        const uint32_t k = t - T_START;
        if (k >= T_RUN) ran = true;
        else cx = -w + (int)((int64_t)(width + w) * k / T_RUN);
    }
    // the logo: the columns he has passed (all of it once he has gone)
    const int lx = (width - a->logo_w) / 2;
    const int reveal = ran ? width : cx + w * 3 / 5;
    if (row >= LOGO_TOP && row < LOGO_TOP + a->logo_h) {
        const uint8_t *s = a->logo + (row - LOGO_TOP) * a->logo_w;
        for (int i = 0; i < a->logo_w; i++) {
            const int x = lx + i;
            if (x >= reveal) break;
            if (x >= 0 && x < width && s[i] != splash_key) dst[x] = s[i];
        }
    }
    if (ran || t < T_START) return;
    // the speed streaks: a few rows of the run, from far behind him up to him, brighter near him
    if (row >= RUN_TOP && row < RUN_TOP + a->run_h && ((row - RUN_TOP) % 9 == 4)) {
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
    if (row >= RUN_TOP && row < RUN_TOP + a->run_h) {
        const int f = (int)((t / T_FRAME) % (uint32_t)a->run_n);
        const uint8_t *s = a->run + ((size_t)f * a->run_h + (size_t)(row - RUN_TOP)) * (size_t)w;
        for (int i = 0; i < w; i++) {
            const int x = cx + i;
            if (x >= 0 && x < width && s[i] != splash_key) dst[x] = s[i];
        }
    }
}
