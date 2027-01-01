// engine.h - the firmware's engines: the part of SRAM that is not always the same
//
// The core (the CPC's bus, HDMI and its sound, the V9990, the command queue, PSRAM) is always there. An engine is code and
// data kept in flash and copied, when it is wanted, to one place in SRAM: the last 66K of the picture's memory (dvi.c).
// The normal engine is that place left to the frame buffer. With any other, HDMI's rows are all made as they are sent,
// in the 84K before it. Changed only by the main loop, between commands; the picture is black for a few frames.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN
#define ENGINE_NORMAL 0
#define ENGINE_SYMBOS 1
#define ENGINES       2
extern volatile uint8_t engine_want, engine_now;    // (the CPC's reset, core 1: engine_want = 0)
void engine_ask(int e);                 // core 0; not one there is none of, nor one while the CPC's screen is on HDMI
void engine_task(void);                 // core 0's main loop
uint32_t engine_room(void);             // bytes of its place the engine loaded leaves free (0: the normal one)

// The second place: two parts of the firmware that not every program uses, each in a piece of SRAM of its own, side by side,
// that can be lent and got back. One is the 3D world with the big maths (UB_3D, UB_3D_DATA in ub_port.h: 17K of code, 49K of
// data), the other the OPL4 (UB_OPL4, UB_OPL4_DATA: 7K and 6K). Both are there from the start and stay until place_lend.
//   The 3D part's data is kept in card memory (PLACE_MEM) meanwhile, and is as it was when it comes back: place_3d(), which
// copro.c calls before each command that may need it (under 3 ms; one byte's look when it is there).
//   The OPL4's is lent only while the chip is silent (nothing written since the reset). Its registers are always there, so a
// program may write them all the same: the main loop brings it back, and it goes on from what they say.
//   Whoever borrows it may use it until the next place_3d() or engine_task(): place_lent counts up when it is taken back.
#define PLACE_MEM 0x660000u             // card memory: 64K
typedef struct { volatile uint8_t away, reset, opl4, spare; } place_out_t;   // the 3D part lent; its reset not done yet (core 1 sets it); the OPL4 lent
extern place_out_t place_out;
extern volatile uint8_t place_opl4_want;    // written to while it was away
extern volatile uint8_t place_opl4_in[2];   // each core: how deep in the OPL4's code (it is not lent under it)
extern uint32_t place_lent;
extern uint8_t place_test;              // the console's "place 1": lent, and filled with rubbish, after every command
void place_init(void);                  // before anything uses either
bool place_lend(uint8_t **at, uint32_t *n, bool opl4);   // core 0, between commands: SRAM to use, n bytes from at (opl4: that part too). false: in use
void place_try(void);
void place_3d_back(void);
void place_opl4_back(void);             // core 0 (at once if it is there)
void place_opl4_away(bool away);        // (opl4.c)
uint32_t place_size(bool opl4);
static inline void place_3d(void) { if (place_out.away | place_out.reset) place_3d_back(); }
#if defined(UB_DEVICE) && UB_DEVICE
#define PLACE_CORE get_core_num()
#else
#define PLACE_CORE 0
#endif
#define PLACE_OPL4_IN()  do { place_opl4_in[PLACE_CORE]++; __atomic_thread_fence(__ATOMIC_SEQ_CST); } while (0)
#define PLACE_OPL4_OUT() do { __atomic_thread_fence(__ATOMIC_SEQ_CST); place_opl4_in[PLACE_CORE]--; } while (0)
UB_EXTERN_C_END
