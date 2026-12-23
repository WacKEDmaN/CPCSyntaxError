// sidtune.h - a C64 tune (.sid, PSID or RSID) played on the card's SID (sid.h)
//
// A .sid file is the tune's own 6502 program (its music driver and its notes). The card runs it: a 6502
// (the documented instructions and the undocumented ones players use) in a 64K C64 memory with no ROMs,
// the tune's init once, then its play routine at its rate (50 Hz, or its CIA timer's), or for RSID and
// play address 0 the interrupt handler its init set up. Its SID writes go to the card's SID with their
// time within the frame (the 6502's cycles), as a Speak&SID's would from the CPC.
//
// The .sid file is in card memory (MEM_WRITE puts it there); the C64's 64K is card memory &710000-&71FFFF.
// Core 0 (the coprocessor's SID_PLAY) starts and stops it; core 1 runs it, a slice at a time.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define SIDTUNE_RAM 0x710000u                   // the C64's 64K in card memory

enum { SIDTUNE_STOPPED, SIDTUNE_PLAYING, SIDTUNE_FAILED };
enum { SIDTUNE_OK, SIDTUNE_NOT_SID, SIDTUNE_BAD_SONG, SIDTUNE_TOO_BIG, SIDTUNE_STUCK, SIDTUNE_BAD_OP };

// core 0: play song (1 to the file's count; 0: its start song) of the .sid file (len bytes) -> SIDTUNE_OK or why not
int sidtune_start(const uint8_t *file, uint32_t len, int song);
void sidtune_stop(void);
uint8_t sidtune_state(void);                    // SIDTUNE_STOPPED / PLAYING / FAILED
uint8_t sidtune_error(void);                    // why it failed (SIDTUNE_STUCK, SIDTUNE_BAD_OP)
uint32_t sidtune_frames(void);                  // play calls since the start
uint16_t sidtune_rate(void);                    // its calls a second
// core 1 (and the emulator, often): run what is due
void sidtune_poll(void);
extern volatile uint32_t sidtune_ticks;         // core 1's time in it (bus ticks: the console's "sound")

UB_EXTERN_C_END
