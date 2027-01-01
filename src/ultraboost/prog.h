// prog.h - card programs (card_prog.h): started, given their turns, their pictures shown in an overlay, their keys and sound
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN
enum { PROG_NONE, PROG_START, PROG_RUN, PROG_ENDED, PROG_FAULT };
extern volatile uint8_t prog_on;            // one is open
int prog_open(const char *args);            // -> 1, or 0: none in the flash, or it does not fit
void prog_close(void);                      // core 0, not from the program's own turn
bool prog_show(int slot, int mode, int w, int h, const uint32_t a[2], uint8_t *const lo[2], uint8_t *const hi[2]);    // where its pictures go (film_show's)
uint32_t prog_page(int slot, uint32_t a);
bool prog_numbers(int slot, const uint8_t **px, const uint8_t **colours, int *w, int *h);   // a large one: shown as it is, a byte a dot
extern volatile uint8_t prog_flip;          // (with the SymbOS engine only) a picture is made: prog_flip_now from the scan-out as HDMI's next begins
#if defined(UB_DEVICE) && UB_DEVICE
void prog_flip_now(void) __attribute__((long_call));     // (the engine's code calls it: the linker would put a stub where the program's memory is)
#else
void prog_flip_now(void);
#endif
void prog_hold(bool on);                    // not while the main loop changes the overlay
bool prog_store(int what, const uint8_t *p, uint32_t n);  // 0 a program (p: its size, 4), 1 its data (the same), 2 the next bytes, 3 the end
void prog_key(int code, bool down);
void prog_status(uint8_t out[12]);
uint32_t prog_task(uint32_t us);            // core 0: a turn, so many microseconds at the most -> what it took
bool prog_draws(void);
void prog_core1(void);                      // core 1: a row of its picture
void prog_let_go(void);                     // core 0, before SRAM lent changes hands: what it had there is kept
void prog_engine_gone(void);
void prog_died(uint32_t *frame, uint32_t back, uint32_t msp); // from the fault handler: the program's own fault. Does not come back                // core 0: its engine goes, and it with it
void prog_sound(int32_t out[8][2]);         // core 1: its sound added
extern volatile uint8_t prog_snd;
void prog_stats(char *out, int n);
void prog_dump(void (*put)(const uint8_t *p, uint32_t n));      // the console's: its last picture
UB_EXTERN_C_END
