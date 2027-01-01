// opl4.h - an OPL4 (YMF278B) made in software, for the card's HDMI sound: its OPL3 (18 FM channels, 36
// operators) and its 24 sample channels, made straight at 48 kHz, OPL4_BLOCK samples at a time.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define OPL4_BLOCK 8

#define OPL4_RAM 0x200000u                      // where its sample RAM starts in its own addresses

void opl4_init(const uint8_t *wave_rom, uint8_t *wave_ram, uint32_t wave_ram_size);   // (rom 0: none)
uint8_t *opl4_mem(uint32_t a);                  // the chip's address a here (0: nothing there)
void opl4_fm_rate(float hz);                    // the FM's sample rate (0: the OPL4's 49516; an AdLib's is 49716)
uint8_t opl4_pcm_read(unsigned reg);
void opl4_reset(void);
void opl4_back(void);                           // (engine.c)
// A card program (prog.c) has the chip to itself: its registers are kept at `at` (OPL4_KEEP bytes), the chip is as after a reset,
// and what the bus writes goes to the kept ones, until it is given back: then it is as they say, no key down
#define OPL4_KEEP 768
void opl4_hold(uint8_t *at);                    // (core 1, in the OPL4's place; nothing if it is held)
bool opl4_held(void);
void opl4_give_back(void);                      // (core 0)
void opl4_bus_write(unsigned what, uint8_t v);  // from the CPC: b9 the wave part, b0-8 the register
void opl4_fm_write(unsigned reg, uint8_t v);   // reg 0-&1FF (bank 1 from &100)
void opl4_pcm_write(unsigned reg, uint8_t v);
void opl4_block(int32_t out[OPL4_BLOCK][2]);   // the next samples, L R, added to out (the chip's 16-bit scale)
void opl4_fm_block(int32_t out[OPL4_BLOCK][2]);
void opl4_pcm_block(int32_t out[OPL4_BLOCK][2]);

UB_EXTERN_C_END
