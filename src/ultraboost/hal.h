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
// core 0, for a moment (under a microsecond): no interrupt while it is held, so core 1 never waits for one to end
uint32_t hal_v9990_lock_short(void);
void hal_v9990_unlock_short(uint32_t irqs);

// Card memory (8 MB PSRAM on the card): the coprocessor's Z-buffer, textures, MEM_READ/WRITE.
// &000000-&07FFFF is the V9990's VRAM.
uint8_t *hal_card_memory(void);
uint32_t hal_card_memory_size(void);
uint8_t *hal_card_private(uint32_t at);                   // the same through the cache, read and written, for a part nothing else looks at (film.c)
void hal_card_private_end(void);                          // what was written so goes to the chip
const uint8_t *hal_card_cached(uint32_t at, uint32_t n);   // the same through the chip's cache, only to be read, as it is now: for data read over and over while nothing writes it

// The card's flash store: 1 MB at the end of flash, kept when the power is off. A read
// gives where the bytes are; a write erases and programs whole 4K sectors (offset and
// length multiples of 4K; the data in SRAM). Core 0.
const uint8_t *hal_store_read(uint32_t offset);
const uint8_t *hal_wave_rom(void);              // the OPL4's sample ROM (Yamaha's YRW801, 2 MB), or 0: none given
uint8_t *hal_prog_flash(void);                  // the emulator's: the flash from &10000000 on as it is now, 16 MB and 8 bytes (prog.c). 0: none
void hal_prog_write(uint32_t at, const void *data, uint32_t len);   // a card program's own flash (prog.c): 4K lines, whole 4Ks; data anywhere
bool hal_store_write(uint32_t offset, const uint8_t *data, uint32_t len);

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

// The CPC's bus driven by the card (cpcbus.c's holds; core 0): nothing else between take and give.
int  hal_bus_take(void);                // the Z80 stopped: 1; 0 no answer (/BUSAK stays high), -1 not now
void hal_bus_give(void);                // every line let go, then the Z80 runs again
void hal_bus_write(uint16_t a, uint8_t d);      // the CPC's memory, as the Z80 would
uint8_t hal_bus_read(uint16_t a);
void hal_bus_out(uint16_t port, uint8_t d);     // only where the same write twice does no harm (the Gate Array)
bool hal_bus_settle(void);              // the screen model has every write the Z80 made; false: not in time

UB_EXTERN_C_END
