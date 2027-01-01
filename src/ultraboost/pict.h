// pict.h - pictures (JPEG, PNG, GIF, BMP): a program sends the file's bytes, the card decodes them and draws any part of the
// picture, at any size, into any drawing (an overlay's, the V9990's own). All of it on core 0, between commands, a
// millisecond or so at a time; the code is in flash and what it keeps is in card memory: the film's megabyte (film.h), so
// opening one closes the other.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN
#define PICT_MEM   0x670000u            // 64K of its own: pict_t; the drawing's rows, when there is no SRAM for them
#define PICT_LINES 0x678000u
#define PICT_RING  0x700000u            // the film's: the file's bytes on their way (64K, or all of a moving GIF), then the picture
#define PICT_END   0x800000u
#define PICT_RING_SIZE 0x10000u
enum { PICT_NONE, PICT_HEAD, PICT_BUSY, PICT_DONE, PICT_CUT, PICT_MOVES, PICT_BAD };     // STATUS's state
enum { PICT_WHY_KIND = 1, PICT_WHY_SORT, PICT_WHY_SIZE, PICT_WHY_FILE };                 // what it cannot: not a picture; a sort it does not know; too large; the file is damaged
typedef struct {
    int mode, w, h;                     // the drawing: SURFACE's mode 2, 4 or 6, and how much of it is this command's
    int dx, dy, dw, dh;                 // where in it the picture goes
    int sx, sy, sw, sh;                 // what of the picture (in its dots as kept)
    uint16_t around;                    // the colour of the rest
    uint8_t *lo, *hi;                   // the drawing's low and high bytes
} pict_draw_t;
extern volatile uint8_t pict_on;        // one is open
int pict_open(uint32_t size);           // -> its number, 1-255 (0: no card memory). size: the file's, 0 not known (a moving GIF needs it)
void pict_close(void);
uint8_t *pict_room(uint32_t *n);        // where the next bytes go, and how many in one piece
void pict_put(uint32_t n);
bool pict_wants(void);                  // more of the file is wanted
bool pict_draw(const pict_draw_t *d);
void pict_ctrl(int what, uint32_t v);
void pict_status(uint8_t out[20]);
uint32_t pict_task(void);               // a piece of the work -> about what it costs the card (us; 0: nothing to do)
void pict_stats(char *out, int n);      // the console's
void pict_test(const uint8_t *file, uint32_t n);    // the console's: a file in the card's flash
UB_EXTERN_C_END
