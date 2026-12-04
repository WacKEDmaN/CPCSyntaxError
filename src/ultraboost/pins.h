// pins.h - Ultraboost pin plan (Waveshare Core2350B2, RP2350B QFN-80)
//
// Every pin that connects to the CPC is on GPIO 0-11 or 20-39 (5 V tolerant).
// GPIO 12-19 = HSTX (DVI). GPIO 40-47 are the ADC pins (not 5 V tolerant): 3.3 V use only.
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

// ---- plain GPIO ----
#define PIN_RESET     37    // /RESET in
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

// ---- the card's I2C and SPI ports (3.3 V only: GPIO 40-47 are the ADC pins) ----
#define PIN_SPI_MISO  40    // J5 pin 5, SPI1 RX
#define PIN_SPI_CS    41    // J5 pin 6, SPI1 CSn
#define PIN_SPI_SCK   42    // J5 pin 3
#define PIN_SPI_MOSI  43    // J5 pin 4, SPI1 TX
#define PIN_I2C_SDA   44    // J4 pin 4, I2C0 (4.7 kohm pull-up on the card)
#define PIN_I2C_SCL   45    // J4 pin 3, I2C0
#define PIN_GP46      46    // J5 pin 7: the second chip select once SPI is on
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
