// opl4io.h - the OPL4 (opl4.c) as the CPC sees it, where MSX's MoonSound is and SymbOS looks (an AMSDAP's &FFxx):
//   &FFC4 / &FFC5  FM bank 0: register, data    read &FFC4 (or &FFC6): status (b7 a timer, b6 timer 1, b5 timer 2)
//   &FFC6 / &FFC7  FM bank 1
//   &FF7E / &FF7F  the sample part: register, data (read &FF7F: the register's; register 6: sample memory)
// No interrupts. Core 1 only, but for opl4io_init.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define OPL4_WAVE_AT   0x680000u                // its sample RAM in card memory
#define OPL4_WAVE_SIZE 0x180000u                // 1.5 MB (the chip's &200000-&37FFFF)

void opl4io_init(void);
void opl4io_reset(void);                        // the CPC's reset
bool opl4io_write(uint16_t a, uint8_t d, uint32_t t);   // A0-A13 of a write -> it was the OPL4's
void opl4io_after_read(uint16_t a);
void opl4io_poll(void);                         // its timers
// the next 8 samples added to out, with the writes up to bus time t done
void opl4io_block(int32_t out[8][2], uint32_t t);
extern volatile bool opl4_on;                   // written to since the reset, or a song plays (else nothing is worked out)
extern volatile uint32_t opl4_ticks, opl4_ticks_max, opl4_full;

UB_EXTERN_C_END
