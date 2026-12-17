// v9990_port.h - the card's V9990 (GFX9000 compatible), &FF60-&FF6F
//
// The chip is the shared core in v9990_core.{h,cpp} (also the emulator's GFX9000).
// v9990_port.cpp puts it behind the card's bus:
//   core 1: every port write, and the side effect of every port read, at the chip's time;
//           then all 16 read values are staged in io_read_table (peekPort), because the bus
//           answers a read before core 1 hears of it.
//   core 0: steps the chip's clock (raster, interrupts, command engine) a slice at a time,
//           and draws the picture.
// The card has no /WAIT: a program must poll TR (P#5 b7) before it moves command data.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

// Port numbers (low nibble), GFX9000 / MSX 60h-6Fh
#define V9990_P_VRAM      0x0   // VRAM data
#define V9990_P_PALETTE   0x1   // palette data
#define V9990_P_COMMAND   0x2   // command data
#define V9990_P_REGDATA   0x3   // register data
#define V9990_P_REGSEL    0x4   // register select
#define V9990_P_STATUS    0x5   // status (read)
#define V9990_P_INTFLAG   0x6   // interrupt flags
#define V9990_P_SYSCTRL   0x7   // system control
#define V9990_P_SUPERIMP  0xF   // Video9000 / superimpose control

void v9990_reset(void);                         // core 1 (CPC /RESET)
void v9990_write(uint8_t p, uint8_t data);      // core 1, OUT to &FF6p
void v9990_after_read(uint8_t p);               // core 1, after IN from &FF6p
void v9990_poll(void);                          // core 1, often: restage, /INT
void v9990_task(void);                          // core 0: step the chip's clock

// Draw into the V9990's image space as a command would not: plain dots, no LOP
// (the coprocessor's drawing target). Core 0, inside v9990_lock.
int  v9990_image_width(void);
int  v9990_image_height(void);
int  v9990_bits_per_dot(void);
void v9990_put_dot(int x, int y, unsigned colour);
unsigned v9990_get_dot(int x, int y);
// VRAM at physical address phys (0-&7FFFF): one block up to the next 64K line of its half
// (the first 64K of each half may be SRAM, the rest PSRAM), or 0 without a chip
uint8_t *v9990_vram_at(uint32_t phys);
// where VRAM lives: fast = the SRAM block (VRAM0's first 64K, then VRAM1's), or 0 when all of it
// is slow (the 512K in physical order)
void v9990_vram_regions(uint8_t **fast, uint8_t **slow);
// The coprocessor's fast dots: non-zero when the V9990 is in a bit-map mode with all 512K (then
// a dot at logical byte L is at physical L & 1 ? 256K + L / 2 : L / 2; v9990_vram_regions says
// where that is), with its bits a dot and image size; else 0 (put and get dots one at a time)
uint8_t *v9990_bitmap(int *bpp, int *width, int *height);
// The card: VRAM lives in `storage` (PSRAM); call before the chip is made.
void v9990_set_vram_storage(uint8_t *storage);
// One line of a `rows`-line picture, `width` RGB332 dots: the V9990's visible field
// (borders included) scaled to fit. Core 0, no lock (reads only; drawLineColours' sprite
// list is core 0's alone on the card).
void v9990_render_row(uint8_t *dst, int width, int row, int rows);
// the same at 16 bits a dot (G5 R5 B5, b15 clear: the V9990's own layout, BD16's 32768 colours), for a narrow picture
void v9990_render_row16(uint16_t *dst, int width, int row, int rows);
bool v9990_narrow(void);                // a picture of 320 dots or fewer in BD16 / YJK / YUV: dvi.c draws it at 16 bits
// How the DVI keeps the colours of the picture as it is now: 0 RGB332 (BD8, whose 256 it has exactly;
// the start-up screen; the display off), 1 a narrow picture at 16 bits, 2 the palette modes: each dot
// its palette entry (v9990_render_index), looked up as a line goes out (v9990_palette15); 3 a wide
// picture at 16 bits: more than the frame buffer holds, its lines made just ahead of the screen
int v9990_depth(void);
uint32_t v9990_depth_key(void);         // the registers a picture's cost depends on
void v9990_render_index(uint8_t *dst, int width, int row, int rows);   // entries 0-63; 64 black
void v9990_palette15(uint16_t *lut);   // 64 of them
void v9990_live_row(uint16_t *dst, int width, int row, int rows);      // as render_row16, the new picture's scroll not taken
// ... from its image row's bytes fetched already (even, odd; the place they came from), and that place
void v9990_live_row_from(uint16_t *dst, int width, int row, int rows, const uint8_t *s0, const uint8_t *s1, int sbase);
bool v9990_live_source(int row, int rows, const uint8_t **even, const uint8_t **odd, int *bytes, int *base);
void v9990_new_picture(void);           // ... but here (core 0, not in an interrupt: the lock)
void v9990_lock(void);
void v9990_unlock(void);
// Page flipping (the coprocessor's double buffer). Inside v9990_lock:
// R#17-24 as one set, taken between pictures (a field start; the card: DVI row 0)
void v9990_queue_scroll(const int regs[8]);
void v9990_set_reg(int r, int v);               // a register, no side effect
int v9990_get_reg(int r);
void v9990_vram_write(uint32_t a, uint8_t v);   // a VRAM byte (P1/P2 logical = physical)
uint8_t v9990_vram_read(uint32_t a);
void v9990_set_palette(int n, int r, int g, int b);   // entry 0-63, 5 bits each
// Pictures started since power-on: the card's DVI frames (each takes SCAY at its row 0), or
// the chip's fields in the emulator. A flip is on screen once this has moved on.
uint32_t v9990_display_frame(void);
// Fields the V9990 has ended since power-on (50 or 60 a second, R#7 PAL).
uint32_t v9990_field(void);
// Picture changes: every write that can alter it (both cores) bumps a counter. The DVI drawer
// draws only while it moves (v9990_picture_still), so a still picture leaves core 0 free.
void v9990_touch(void);
uint32_t v9990_changes(void);
bool v9990_picture_still(uint32_t since);

UB_EXTERN_C_END

#ifdef __cplusplus
#include "v9990_core.h"
// The chip itself. The card makes its own (VRAM in PSRAM); the emulator attaches its GFX9000.
void v9990_attach(UB_V9990_NS::V9990 *chip);
UB_V9990_NS::V9990 *v9990_chip();
#endif
