// m33.h - the card's processor for card programs in the emulator: an Arm Cortex-M33 (Armv8-M Mainline with the DSP and the
// single-precision floating-point extensions, as the RP2350 has it), read from its code and done step by step. So the program that runs
// on the card (DOOM.UBP) runs in the emulator as it is, on every system. Not in the firmware: the card has the real one.
//
// It knows nothing of the card: prog.c gives it memory, and does what the program asks for (m33_host).
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN
enum { M33_OK, M33_PAUSED, M33_FAULT };

typedef struct {
    uint32_t r[17];                         // r13 the stack, r14, r15 where it is; r16 is always 0 (the core's own)
    uint32_t s[32];                         // the floating-point registers
    uint32_t nz, c, v, q, ge, fpscr;        // the flags: nz is a result, N its top bit, Z set when it is 0
    uint32_t why, at;                       // a fault: the instruction or the address it was about
} m33_t;
extern m33_t m33;

// Memory: a megabyte at a time. p 0: nothing there. Each block needs 8 bytes more behind its end
void m33_map(uint32_t at, uint8_t *p, bool write);
// Where instructions are kept once they are read: two places (flash; SRAM, where a write makes it forget them)
bool m33_code(uint32_t flash, uint32_t flash_n, uint32_t sram, uint32_t sram_n);
void m33_reset(void);                       // registers, cache and what was read forgotten
int  m33_run(int32_t cycles, int32_t *took);    // at most so many of the processor's cycles
void m33_pause(void);                       // from m33_host: the turn ends after this call
int32_t m33_left(void);                     // from m33_host and m33_io: cycles of the turn not used yet
// n bytes the program named, or 0: not its memory
uint8_t *m33_mem(uint32_t at, uint32_t n, bool write);

// Given by prog.c. A call to an address below 1 MB: done there, r0 the answer
void m33_host(uint32_t at);
bool m33_io(uint32_t at, uint32_t *value);  // a read where no memory is: false, a fault
UB_EXTERN_C_END
