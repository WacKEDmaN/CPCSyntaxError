// film.h - films (.UBF, filmcodec.h): a program sends the file's bytes, the card does the rest: it keeps them, decodes the
// pictures, scales them into an overlay's drawing (or any drawing), shows each at its time, and plays the sound on HDMI.
// Core 0 decodes, between commands, a millisecond or two at a time; core 1 draws the picture before meanwhile, and plays the sound.
// Its memory is the last megabyte of card memory: the end of the OPL4's sample RAM.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN
#define FILM_MEM   0x700000u            // two pictures (128K each), film_t, 64K of sound; then, from FILM_RING, the file's bytes
#define FILM_RING  0x780000u
#define FILM_RING_SIZE 0x80000u
enum { FILM_NONE, FILM_HEAD, FILM_FILL, FILM_PLAY, FILM_PAUSE, FILM_END, FILM_BAD };
extern volatile uint8_t film_on;        // one is open
extern volatile uint8_t film_snd;       // core 1 is to play its sound
int film_open(void);                    // -> its number, 1-255 (0: no card memory)
void film_close(void);
uint8_t *film_room(uint32_t *n);        // where the next bytes go, and how many in one piece
void film_put(uint32_t n);              // n more are there
bool film_show(int slot, int mode, int w, int h, const uint32_t a[2], uint8_t *const lo[2], uint8_t *const hi[2]);   // the drawings (SURFACE's mode, both the same: one only), and where their low and high bytes are
void film_ctrl(int what, uint32_t v);
void film_status(uint8_t out[20]);
uint32_t film_page(int slot, uint32_t a);   // OVERLAY's address: of the film's two drawings the one that is shown
uint32_t film_task(void);               // core 0: a piece of the work -> the time it would take the card (us; 0: nothing to do)
bool film_draws(void);                  // a drawing is being made: core 1, among its long jobs, calls
void film_core1(void);                  // ... this: a row of it
void film_let_go(void);                 // core 0, before SRAM lent or an engine goes: core 1 stops (film_task sets it to work again)
void film_sound(int32_t out[8][2]);     // core 1: its sound added
void film_stats(char *out, int n);      // the console's
void film_test(const uint8_t *file, uint32_t n, int kbs, bool sums);     // the console's: a whole file sent by the card itself, kbs KB a second (0: as it has room); sums: of every picture (slower)
UB_EXTERN_C_END
