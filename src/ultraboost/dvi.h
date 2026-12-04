// dvi.h - the card's HDMI output (DVI through HSTX, GPIO 12-19): 720x576 at 50 Hz, 640x480 at
// 60 Hz or 800x600 at 60 Hz (|SCREEN's output). It shows the V9990's picture (a 640x240 RGB332
// frame buffer in SRAM, each line twice, centred) or the CPC's own screen (cpcvid.h: drawn a line
// at a time in the scan-out interrupt; 720 x 576, centred at 800x600, its middle at 640x480). Core 0 draws the V9990's frame buffer a line at a time
// (dvi_render_step), at its own pace: the picture can tear.
#pragma once
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define DVI_FB_WIDTH  640
#define DVI_FB_HEIGHT 240
#define DVI_OUTPUTS   3                 // |SCREEN's o: 0 720x576 50 Hz, 1 640x480 60 Hz, 2 800x600 60 Hz

void dvi_init(void);                    // core 0; clk_hstx from the USB PLL (USB elsewhere)
void dvi_render_step(void);             // core 0: draw the next frame-buffer line
uint32_t dvi_time_picture(void);        // the console: one whole picture drawn now -> us
// The scan-out interrupt's time (the console's "dvistat": cleared, then read after a second):
// all of it and how many, and the CPC picture's line drawing in it
extern volatile uint32_t dvi_frame_us;   // the last picture's time (us)
extern volatile uint32_t dvi_irq_us, dvi_irq_n, dvi_line_us, dvi_line_n, dvi_frames, dvi_restarts;   // (restarts: the stream lost step)

UB_EXTERN_C_END
