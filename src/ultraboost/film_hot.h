// film_hot.h - film_hot.c's, and its copy's in the SymbOS engine (engine_now == ENGINE_SYMBOS only)
#pragma once
#include <stdint.h>
#include "ub_port.h"
struct fc_s;
#define FILM_STRIP 18432u       // SRAM for a strip (512 dots across at the most)
#define FILM_DOTS_HAVE 16u      // of film_dots' strip: what it holds from the last call; all FF: nothing, a new picture
#define FILM_KEEP(w) (6u * (w))
void film_squares(struct fc_s *f, int row, uint8_t *strip, uint8_t *keep, uint8_t *out);     // a row of 16 x 16 squares
void film_dots(const struct fc_s *f, uint8_t *to, uint8_t *to2, int ow, int oh, int stride, int y, int y1, int few, uint8_t *strip);     // rows y to y1 of the ow x oh drawing: its low bytes at `to`, its high ones at `to2`; few: 4096 colours, not 32768
void film_squares_e(struct fc_s *f, int row, uint8_t *strip, uint8_t *keep, uint8_t *out);
void film_dots_e(const struct fc_s *f, uint8_t *to, uint8_t *to2, int ow, int oh, int stride, int y, int y1, int few, uint8_t *strip);
