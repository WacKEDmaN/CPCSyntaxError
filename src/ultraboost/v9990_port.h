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
void v9990_core1(void);         // core 1's loop: the commands, core 0 being away
extern uint32_t v9990_core1_slices;
void v9990_task(void);                          // core 0: step the chip's clock

// v9990_bench.cpp: the V9990 timed on the card (console: vbench, vreplay)
void v9990_bench_core1(void);
void v9990_bench(bool as_shown, bool load);
void v9990_replay(uint32_t place, uint32_t words, bool load);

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
// 4 a wide desktop mode (v9990_even) of the palette's colours: its own dots (v9990_render_even)
int v9990_depth(void);
// Is the mode one whose own dots the output keeps (dvi.h, dvi_even): 1 B3 (512 dots), 2 B4 and B2 (768, 384), 3 B7 (1024),
// of 2 or 4 bits a dot; 0 any other. The row drawers then take a width of dvi_even's: each dot once.
int v9990_even(void);
int v9990_across(void);         // the timing model: the dots across the mode shows (256 to 1024)
bool v9990_overlays_on(void);
extern uint8_t v9990_live_all;
void v9990_render_even(uint8_t *dst, int width, int row, int rows);    // palette entries, four in three bytes
uint32_t v9990_depth_key(void);         // the registers a picture's cost depends on
void v9990_render_index(uint8_t *dst, int width, int row, int rows);   // entries 0-63; 64 black
void v9990_palette15(uint16_t *lut);   // 64 of them
void v9990_live_row(uint16_t *dst, int width, int row, int rows);      // as render_row16, the new picture's scroll not taken
// ... from its image row's bytes fetched already (even, odd; the place they came from), and that place
// (ov: the overlays' own bytes for that row, brought into SRAM: from: where they are in card memory, a stream of `bytes` of the
// even half and one of the odd; at: here, the odd half's after them. NULL: not here)
typedef struct { const uint8_t *from, *odd, *at; int bytes; } v9990_ov_row_t;
#define V9990_OV_RUNS 4
#define V9990_OVERLAYS 8
// which overlays that row shows (their from, odd, bytes) -> how many; run[i]: the parts of overlay i that show, in words of
// each half (from, to), runs[i] of them. s0, s1: the image row's bytes when they have been fetched
int v9990_live_overlays(int row, int rows, const uint8_t *s0, const uint8_t *s1, v9990_ov_row_t ov[V9990_OVERLAYS], uint16_t run[V9990_OVERLAYS][V9990_OV_RUNS][2], uint8_t runs[V9990_OVERLAYS]);
void v9990_live_row_from(uint16_t *dst, int width, int row, int rows, const uint8_t *s0, const uint8_t *s1, int sbase, const v9990_ov_row_t *ov);
bool v9990_live_source(int row, int rows, const uint8_t **even, const uint8_t **odd, int *bytes, int *base);
// the same from SRAM: only while the SymbOS engine is loaded (engine.h)
int v9990_live_overlays_e(int row, int rows, const uint8_t *s0, const uint8_t *s1, v9990_ov_row_t ov[V9990_OVERLAYS], uint16_t run[V9990_OVERLAYS][V9990_OV_RUNS][2], uint8_t runs[V9990_OVERLAYS]);
void v9990_live_row_from_e(uint16_t *dst, int width, int row, int rows, const uint8_t *s0, const uint8_t *s1, int sbase, const v9990_ov_row_t *ov);
bool v9990_live_source_e(int row, int rows, const uint8_t **even, const uint8_t **odd, int *bytes, int *base);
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
// Overlay `slot` (copro.h, OVERLAY): key < 0 off; else the picture at lo, hi (its even and odd bytes; stride: the bytes a
// line has in each), 8 or 16 bits a dot, where a 4 bit image has the colour key inside x y w h of its display. front: before the other slots from now on
// (bits over 255: a picture of colour numbers, stride dots across and bits >> 8 rows, made w by h; lo: a byte a dot, hi: its 256 colours, 16 bits each)
void v9990_overlay_from(int slot, const uint8_t *lo, const uint8_t *hi, int stride, int rows);   // its dots come from there now, as they are (rows 0: 8 or 16 bits)
void v9990_overlay_alone(int slot, bool on);     // the V9990's cursors (a mouse pointer) not shown while it is
void v9990_overlay(int slot, int key, int x, int y, int w, int h, bool twice, int bits, const uint8_t *lo, const uint8_t *hi, int stride, bool image, bool front);
bool v9990_overlay_unseen(int slot, uint32_t row, uint32_t rows);   // HDMI being at that row of so many: none of the slot's for a while (its drawing can change with no tear)
void v9990_overlay_move(int slot, const uint8_t *from, const uint8_t *to, uint32_t size);   // if its dots come from that drawing, they come from the other from now on (film.c)
void v9990_overlay_front(int slot);     // (-1: all in their first order, 3 at the back)
bool v9990_overlay_shown(void);         // on, the mode one for it, and the output keeping up with it
extern volatile uint8_t v9990_overlay_lost;   // (dvi.c: its lines at 16 bits came too slowly: RGB332 without it)
uint32_t v9990_changes(void);
bool v9990_picture_still(uint32_t since);

UB_EXTERN_C_END

#ifdef __cplusplus
#include "v9990_core.h"
// The chip itself. The card makes its own (VRAM in PSRAM); the emulator attaches its GFX9000.
void v9990_attach(UB_V9990_NS::V9990 *chip);
UB_V9990_NS::V9990 *v9990_chip();
#endif
