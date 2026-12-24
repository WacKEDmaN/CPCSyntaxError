// pins.h - Ultraboost pin plan (Waveshare Core2350B2, RP2350B QFN-80)
//
// Every pin wired straight to the CPC is on GPIO 0-11 or 20-39 (5 V tolerant).
// GPIO 12-19 = HSTX (DVI). GPIO 40-47 are the ADC pins (not 5 V tolerant): their CPC
// signals go through a level shifter module, or a diode (hardware/FULL_BUS_PLAN.md).
//
// A PIO block sees 32 pins, and pin numbers wrap at 32. The ROM path needs D0-D7, A0-A13,
// /ROMEN and ROMDIS in ONE block, so they sit on the "lower ring" GPIO 20..31,0..11
// (24 pins, contiguous mod 32 for GPIOBASE 0). A14, A15 and the strobes are on GPIO 32-36,
// which only a GPIOBASE 16 block sees.
#pragma once

// ---- lower ring (PIO0 and PIO2, GPIOBASE 0) ----
#define PIN_A3        0     // A3..A13 = GPIO 0..10
#define PIN_ROMEN     11    // /ROMEN in (Gate Array: ROM read)
#define PIN_HSTX_BASE 12    // GPIO 12..19 DVI (not CPC): which does what, below
#define PIN_ROMDIS    20    // ROMDIS out (PIO1 drives it, PIO0 reads it back)
#define PIN_D0        21    // D0..D7 = GPIO 21..28
#define PIN_A0        29    // A0..A2 = GPIO 29..31

// ---- upper only (PIO1, GPIOBASE 16) ----
#define PIN_A14       32
#define PIN_A15       33
#define PIN_IORQ      34
#define PIN_RD        35
#define PIN_WR        36
#define PIN_MREQ      37    // /MREQ: beside the other strobes, straight to the CPC (the card may drive it)

// ---- plain GPIO ----
#define PIN_INT       38    // /INT out, open drain (low = asserted, input = released)
#define PIN_LED       39    // the module's own red LED (LED1 + 470 ohm to GND on the module)
// ---- DVI (HSTX can drive any lane from any of GPIO 12-19: the board's order, which lets its
// eight traces run uncrossed and the same length; the Adafruit breakout's header pin in brackets)
#define PIN_DVI_CKN   12    // clock -  (TXC- 1)
#define PIN_DVI_CKP   13    // clock +  (TXC+ 2)
#define PIN_DVI_D0N   14    // lane 0 - (TX0- 4)
#define PIN_DVI_D0P   15    // lane 0 + (TX0+ 5)
#define PIN_DVI_D1N   16    // lane 1 - (TX1- 7)
#define PIN_DVI_D1P   17    // lane 1 + (TX1+ 8)
#define PIN_DVI_D2N   18    // lane 2 - (TX2- 10)
#define PIN_DVI_D2P   19    // lane 2 + (TX2+ 11)

// ---- the rest of the CPC bus (3.3 V pins: through the level shifter, but RAMDIS) ----
#define PIN_BUSRQ     40    // /BUSRQ out, open drain
#define PIN_BUSAK     41    // /BUSAK in
#define PIN_NMI       42    // /NMI out, open drain
#define PIN_READY     43    // READY in (the Gate Array's /WAIT for the Z80)
#define PIN_RAMDIS    44    // RAMDIS out: high = the CPC's RAM off (through a Schottky diode)
#define PIN_RESET     45    // /RESET in
#define PIN_BUSRESET  46    // BUS RESET out, open drain: low resets the CPC
#define PIN_PSRAM_CS  47    // inside the module - never use

#ifndef __cplusplus
_Static_assert(PIN_A0 + 3 == 32 && PIN_A3 == 0, "A0..A13 must be contiguous mod 32");
_Static_assert(PIN_ROMEN == PIN_A3 + 11, "/ROMEN follows A13");
_Static_assert(PIN_D0 == PIN_ROMDIS + 1 && PIN_D0 + 8 == PIN_A0, "ring order");
_Static_assert(PIN_ROMDIS >= 16 && PIN_ROMDIS <= 31, "ROMDIS must be in both windows");
#endif

// Decode a raw GPIO 0..31 sample (io_rec record)
static inline unsigned raw_addr14(unsigned raw) { return ((raw >> PIN_A0) | (raw << 3)) & 0x3FFFu; }
static inline unsigned raw_data(unsigned raw)   { return (raw >> PIN_D0) & 0xFFu; }
