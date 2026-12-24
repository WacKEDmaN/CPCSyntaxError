// scope.h - the sound's channels copied as they are made, for the coprocessor to draw (CMD_SCOPE, copro_scope.inc)
//
// Core 1 makes the sound 8 samples at a time; while a scope is on it leaves, for each block, two samples (12 kHz)
// of every channel that has a place in the ring, and four (24 kHz, both sides together) of the whole mix.
// The memory is the coprocessor's texture copy (16K of SRAM), lent while the scope is on.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

// the channels: the OPL4's FM 0-17, its samples 18-41, the CPC's A B C 42-44, PlayCity's right 45-47 and left 48-50
enum { SCOPE_FM = 0, SCOPE_PCM = 18, SCOPE_PSG = 42, SCOPE_PC_R = 45, SCOPE_PC_L = 48, SCOPE_SRCS = 51 };
#define SCOPE_SLOTS 24                          // channels kept at once
#define SCOPE_LEN   256                         // samples of each: 21 ms
#define SCOPE_MIX   1024                        // of the mix: 43 ms
#define SCOPE_BYTES ((SCOPE_SLOTS * SCOPE_LEN + SCOPE_MIX) * 2)

extern volatile bool scope_live;                // core 1: this block is being copied
extern volatile uint32_t scope_pos;             // blocks copied
extern uint8_t scope_slot[SCOPE_SRCS];          // each channel's place in the ring; 255: none
extern volatile uint8_t scope_heard[SCOPE_SRCS];   // set when a channel makes a sound (core 0 clears it)

// core 0
void scope_start(int16_t *mem);                 // SCOPE_BYTES of SRAM
void scope_stop(void);                          // (core 1 is out of the memory when it returns)
// core 1, around and in a block
void scope_begin(void);
void scope_end(void);
void scope_tap(unsigned src, const int32_t o[8]);
void scope_ay(unsigned k, const uint32_t psg[3], const uint32_t r[3], const uint32_t l[3]);   // sample k (0-7) of the block
void scope_mix(unsigned k, int32_t both);

UB_EXTERN_C_END
