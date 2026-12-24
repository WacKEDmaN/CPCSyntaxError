// rom.h - upper ROM manager: RAM slots, ROM number map, built-in images, ports &FF50-&FF5F
//
// The CPC selects an upper ROM with OUT &DFxx,n. If ROM n is mapped to a card slot, the card
// drives ROMDIS and serves the reads from that slot. Slots are 16 KB in SRAM (the bus needs
// SRAM speed). Images come from flash (built in) or from the CPC through the ports below,
// so a slot is a "pseudo ROM" the CPC can change at run time.
//
// Ports (high byte &FF):
//   &FF50 W  ROM number to work on (0-255)
//   &FF51 W  offset low byte        \ 14-bit offset in that ROM, auto-increments
//   &FF52 W  offset high byte (b0-5)/ on every &FF53 access
//   &FF53 RW data byte at the offset
//   &FF54 W  command: 1 = MAP (give the ROM a slot, contents kept if it had one; new = &FF)
//                     2 = UNMAP (free its slot)
//                     3 = FILL &FF
//                     4 = RESTORE (reload its built-in image, if any)
//   &FF55 R  status: b0 = ROM is mapped, b1 = last command failed, b2 = ROM is built in
//   &FF56 R  free slots
//   &FF57 R  number of slots
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define ROM_SLOTS 2                     // 2 x 16 KB of SRAM: the Ultraboost ROM and a pseudo ROM (a third went to the OPL4)
                                        // (a canvas is one). Other ROMs: an external ROM board. (16
                                        // until the V9990's picture took the SRAM: v9990_port.cpp)

#define PORT_ROM_BASE 0x50
#define ROM_P_SELECT  0x0
#define ROM_P_ADDR_LO 0x1
#define ROM_P_ADDR_HI 0x2
#define ROM_P_DATA    0x3
#define ROM_P_CMD     0x4
#define ROM_P_STATUS  0x5
#define ROM_P_FREE    0x6
#define ROM_P_SLOTS   0x7

#define ROM_CMD_MAP     1
#define ROM_CMD_UNMAP   2
#define ROM_CMD_FILL    3
#define ROM_CMD_RESTORE 4

void rom_init(void);                    // core 1: load built-in images, map them
void rom_reset(void);                   // core 1: CPC /RESET (mapping and contents kept)
void rom_cpc_select(uint8_t n);         // core 1: OUT &DFxx,n
void rom_write(uint8_t p, uint8_t data);// core 1: OUT &FF5p
void rom_after_read(uint8_t p);         // core 1: after IN &FF5p
// The coprocessor's CPC canvas: ROM n's slot (mapped, cleared to 0, if it had none), or
// NULL when no slot is free. Core 1.
uint8_t *rom_canvas(uint8_t n);

// For the USB console: ROM n's slot (-1 = not on the card), whether a slot is a canvas, the
// ROM the CPC selected last
int rom_slot_of(uint8_t n);
bool rom_slot_is_canvas(int slot);
uint8_t rom_selected(void);

UB_EXTERN_C_END
