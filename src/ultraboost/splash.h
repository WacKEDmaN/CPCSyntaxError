// splash.h - the HDMI start-up screen: the ULTRABOOST logo, revealed by the mascot running across
// (splash.c; the art: splash_art.c, made by splash/make_splash.py). Shown on the V9990's output from
// power-on (and again from each CPC reset) until the CPC first writes to the V9990 or sends the coprocessor a command.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

extern volatile bool splash_on;
void splash_restart(void);                                  // the CPC's /RESET: again from the start
void splash_end(void);                                      // the CPC has started using the card
void splash_row(uint8_t *dst, int width, int row, int rows); // a row of the frame buffer (RGB332)

extern const uint8_t splash_key;
extern const int splash_logo_w, splash_logo_h;
extern const int splash_run_w, splash_run_h, splash_run_n;
extern const uint8_t splash_logo[], splash_run[];

#ifdef __cplusplus
}
#endif
