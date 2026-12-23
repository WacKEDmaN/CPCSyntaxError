// sid.h - a SID (MOS 6581/8580) made in software, for the card's HDMI sound (sound.c plays it)
//
// The CPC writes it as it writes a Speak&SID: register n (0-28, the C64's &D400 + n) at &FAC0 + n, the
// chip clocked at 1 MHz. What is made: three voices (24-bit oscillators; triangle, sawtooth, pulse and
// noise, combined ones as the AND of them; ring modulation and hard sync, taken a sample at a time), the
// ADSR envelopes with the chip's rate table and its exponential decay, and the filter as a state-variable
// one (low, band and high pass, resonance, the 8580's straight cutoff curve), the volume, voice 3 off.
// Not made: the registers read back (OSC3, ENV3, the paddles), the 6581's quirks.
#pragma once
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define SID_REGS 29

void sid_reset(void);                   // all quiet, as at power-on
void sid_write(unsigned reg, uint8_t v);   // reg 0-28
void sid_clock(uint32_t hz);             // its clock (sid_reset: 1 MHz, Speak&SID's)
int32_t sid_sample(void);               // the next 48 kHz sample (mono, about +-1900 for one voice at full)
extern uint8_t sid_reg[SID_REGS];       // (as written: the console's "sound")

UB_EXTERN_C_END
