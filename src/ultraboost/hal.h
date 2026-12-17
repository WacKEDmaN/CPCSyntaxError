// hal.h - the card's control pins, clock and core lock, as the device code sees them
//
// Firmware: hal_pico.c. Emulator: emulator/src/core/ultraboost.cpp.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

void hal_control_init(void);            // /INT released, /RESET an input
void hal_set_int(bool asserted);        // /INT (open drain)
bool hal_reset_low(void);               // CPC /RESET is low now

// Time in 4 MHz units (the unit the V9990 core counts in): the card's own clock.
long long hal_now_cycles(void);

// The V9990 core is used by both cores on the card: one lock around every use.
void hal_v9990_lock(void);
void hal_v9990_unlock(void);

// Card memory (8 MB PSRAM on the card): the coprocessor's Z-buffer, textures, MEM_READ/WRITE.
// &000000-&07FFFF is the V9990's VRAM.
uint8_t *hal_card_memory(void);
uint32_t hal_card_memory_size(void);

// The card's flash store: 1 MB at the end of flash, kept when the power is off. A read
// gives where the bytes are; a write erases and programs whole 4K sectors (offset and
// length multiples of 4K; the data in SRAM). Core 0.
const uint8_t *hal_store_read(uint32_t offset);
bool hal_store_write(uint32_t offset, const uint8_t *data, uint32_t len);

// The card's I2C port (I2C0: SDA GP44, SCL GP45) and SPI port (SPI1: MISO GP40, SCK GP42,
// MOSI GP43; chip selects GP41 and GP46, driven as plain outputs). 3.3 V only. Core 0; each
// call runs to the end.
void hal_i2c_setup(uint32_t hz);        // 0: off (the pins let go)
// One transaction to the 7-bit address: nw bytes written, then (a repeated start) nr bytes
// read, then a stop. nw = nr = 0: the address alone (is anybody there?).
// -> 0 done, 1 not acknowledged, 2 timeout
int  hal_i2c_xfer(uint8_t addr, const uint8_t *w, uint32_t nw, uint8_t *r, uint32_t nr);
void hal_spi_setup(uint32_t hz, uint8_t mode);  // mode 0-3 (CPOL = b1, CPHA = b0); hz 0: off
void hal_spi_cs(int cs, bool level);    // cs 0: GP41, 1: GP46
// n bytes each way: w 0 sends `fill` each time; r 0 drops what comes back
void hal_spi_xfer(const uint8_t *w, uint8_t fill, uint8_t *r, uint32_t n);

// A DMA channel for SRAM, core 0; to or from card memory (PSRAM) the CPU does it at once instead: a
// DMA waiting for the PSRAM held up the HDMI's channel, and the picture broke up (hal_pico.c).
// Each call starts a transfer and returns; the
// next call, or hal_dma_wait, waits for the last one first. Low priority: the CPC bus engine's
// channels go first. Addresses and counts in 32-bit words (dst and src 4-aligned).
// The emulator: done at once (memset / memcpy).
void hal_dma_fill32(void *dst, uint32_t word, uint32_t words);
void hal_dma_copy32(void *dst, const void *src, uint32_t words);
void hal_dma_copy16(void *dst, const void *src, uint32_t halves);   // (2-aligned, counted in 16-bit halves)
void hal_dma_wait(void);
bool hal_dma_busy(void);

UB_EXTERN_C_END
