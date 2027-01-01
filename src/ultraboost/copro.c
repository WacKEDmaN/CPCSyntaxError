// copro.c - math / 3D coprocessor (see copro.h). Ported from Ultraboost v7 coprocessor.cpp.
//
// Core 1 collects a command and its operands (copro_write) and queues the complete command;
// core 0 runs it (copro_task) and queues the result bytes; core 1 puts them on the bus
// (copro_poll). Both queues have one writer and one reader.
#include "copro.h"
#include "cpcbus.h"
#include "cpcvid.h"
#include "dvi.h"                         // (DVI_OUTPUTS)

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "bus.h"
#include "devices.h"
#include "hal.h"
#include "rom.h"
#include "v9990_port.h"
#include "help_text.h"
#include "splash.h"
#include "song.h"
#include "film.h"
#include "pict.h"
#include "prog.h"
#include "engine.h"

// UB_HOT: the innermost drawing loops run from SRAM. The XIP cache is shared by the flash (the
// code) and the PSRAM (VRAM, the Z-buffer, textures): streaming those pushed the code out of the
// cache, a miss a few dots (measured on the card). UB_NOLIB: and no loop turned into a call to
// the library's memset (in flash).
#if defined(UB_DEVICE) && UB_DEVICE
#define UB_HOT(name) __not_in_flash_func(name)
#define UB_HOTDATA __attribute__((section(".time_critical.data")))   // constant tables read by hot code
#define UB_NOLIB __attribute__((optimize("no-tree-loop-distribute-patterns")))
// UB_NEAR: the 3D world's code that stays in flash, one block in this order (ld/default_text_excludes.incl).
// The cache is 2 ways of 8K: code 8K apart shares its lines. Spread over the flash, w_poly, w_lut, w_draw_fc
// and texs_fast once fell on the same ones: W_DRAW 9 to 75% slower (measured, 2026-12-25). One copy of each.
#define UB_NEAR(order, name) __attribute__((noinline, noclone, section(".text_near3d." #order "." #name))) name
#else
#define UB_HOT(name) name
#define UB_HOTDATA
#define UB_NOLIB
#define UB_NEAR(order, name) name
#endif

#define PORT(p) ((uint8_t)(PORT_COPRO_BASE | (p)))


// ---------------------------------------------------------------- queues
#define CMDQ_SIZE 4096u                         // command bytes (op, len lo, len hi, operands)
#define RESQ_SIZE 1024u                         // result bytes

static uint8_t  cmdq[CMDQ_SIZE];
static volatile uint32_t cmdq_w, cmdq_r;        // w: core 1, r: core 0
static uint8_t  resq[RESQ_SIZE];
static volatile uint32_t resq_w, resq_r;        // w: core 0, r: core 1
static volatile uint32_t executing;             // core 0 is running a command
static volatile uint8_t  flags;                 // OVF, DIV0 of the last command

// core 1: the command being collected
static int      cur_op = -1;
static uint32_t cur_need, cur_have;
static uint8_t  cur_hdr[24];                    // the header of a variable-length command (W_RAY: 19)
static uint32_t cur_start;                      // its place in cmdq
static uint8_t  status_q;                       // QFULL, sticky until reset
static int      staged_status = -1;

// state (core 0, except the canvas, which core 1 sets)
static uint32_t zbuf_addr = 0x280000, tex_addr = 0x300000;
// The drawing state every dot reads, as one struct: each global on its own is an address loaded
// from a literal and then the value (the build puts each in a section of its own); members of one
// struct share the one address. The names are kept (below).
static struct {
    int clip_x, clip_y; unsigned clip_w, clip_h;    // the viewport and the image, as one rectangle
    uint8_t *fd8; uint32_t fd8_row;                 // (the fast dots: fd_resolve)
    int pg_cur; bool pg_double; int pg_draw;        // (the V9990 double buffer)
    int vpx0, vpy0, vpw, vph;                       // the viewport, resolved for this command
    int imgw, imgh;
    uint8_t *fd_vram, *fd_fast;
    int fd_bpp, fd_lb, fd_wm, fd_hm;
} ub_hs = { .pg_cur = -1 };
#define clip_x ub_hs.clip_x
#define clip_y ub_hs.clip_y
#define clip_w ub_hs.clip_w
#define clip_h ub_hs.clip_h
#define fd8 ub_hs.fd8
#define fd8_row ub_hs.fd8_row
#define pg_cur ub_hs.pg_cur
#define pg_double ub_hs.pg_double
#define pg_draw ub_hs.pg_draw
#define vpx0 ub_hs.vpx0
#define vpy0 ub_hs.vpy0
#define vpw ub_hs.vpw
#define vph ub_hs.vph
#define imgw ub_hs.imgw
#define imgh ub_hs.imgh
#define fd_vram ub_hs.fd_vram
#define fd_fast ub_hs.fd_fast
#define fd_bpp ub_hs.fd_bpp
#define fd_lb ub_hs.fd_lb
#define fd_wm ub_hs.fd_wm
#define fd_hm ub_hs.fd_hm
static bool zr_all;                             // (below: the Z-buffer's part to clear)
// (below, mem_ptr: the lazy Z-buffer clear)
static inline void zs_wait(void);              // (below, zc_store: its Z values' DMA)
static uint32_t zv_lo_a, zv_hi_a;
static void zv_flush(void);
static bool zv_on;
static uint8_t *zv_base;
static int zv_w, zv_h;
bool copro_zbuf_full;                           // (the bench: every ZBUF_CLEAR a full one)
static uint8_t  tex_w_log2 = 5, tex_h_log2 = 5;
static int16_t  vp_x, vp_y, vp_w, vp_h;         // vp_w = 0: the whole V9990 image
static uint8_t *volatile canvas;                // a card ROM slot, or none
static uint16_t canvas_ma = 0x3000;             // screen start (R12/R13) of the canvas
static uint8_t  canvas_r1 = 40;                 // characters a line
static uint8_t  out_format;                     // CMD_SET_FORMAT (core 0)
static volatile bool canvas_new;               // core 1 changed the canvas: all of it is new

static bool bus_job, bus_look, bus_show;                  // the CPC's bus being used (cpcbus.c); its result has the banking too
static void ext_reset(void);                    // sprites, objects, the Mandelbrot job
copro_work_t copro_work;                        // the timing model's counts (copro.h)
static uint32_t w_tm_tris, w_tm_faces, w_tm_evals, w_tm_verts;   // the same for the 3D world (W_*)
static uint32_t w_tm_spr;                       // billboards (W_SPRITEX) not passed over at once
static bool bench_drop;                         // the bench: results dropped (nobody reads them)
static void late_reset(void);                   // pages, scroll, console, hardware sprites

// ---------------------------------------------------------------- operand lengths
static int fixed_len(uint8_t op) {
    switch (op) {
    case CMD_NOP: case CMD_VERSION: case CMD_ZBUF_CLEAR: case CMD_MAT_IDENTITY: return 0;
    case CMD_SET_VIEWPORT: return 8;
    case CMD_TEX_SIZE: return 2;
    case CMD_SCREEN: case CMD_HDMI: case CMD_CONFIG: return 2;
    case CMD_CONFIG_GET: return 1;
    case CMD_GFX_GET: return 4;
    case CMD_HELP: return 3;                            // header (variable): part width n, then n name bytes
    case CMD_SET_VGA_MODE: return 1;
    case CMD_CPC_POKE: return 3;
    case CMD_CPC_FILL: return 5;
    case CMD_CPC_PIXEL_M0: case CMD_CPC_PIXEL_M1: return 3;
    case CMD_CPC_PIXEL_M2: return 4;
    case CMD_CPC_LINE: case CMD_CPC_RECT_FILL: return 10;
    case CMD_CPC_SCROLL_HW: return 2;
    case CMD_CPC_CANVAS: return 2;
    case CMD_SET_FORMAT: return 1;
    case CMD_MUL16: case CMD_DIV16: case CMD_MUL16S: case CMD_SQRT32: return 4;
    case CMD_MUL32: return 8;
    case CMD_SIN: case CMD_COS: return 1;
    case CMD_ATAN2: return 4;
    case CMD_FP_MUL: case CMD_FP_DIV: return 8;
    case CMD_FP_SQRT: case CMD_FP_ABS: return 4;
    case CMD_LERP: return 12;
    case CMD_CLAMP16: return 6;
    case CMD_VEC_DOT: case CMD_VEC_CROSS: case CMD_VEC_ADD: case CMD_VEC_REFLECT: return 24;
    case CMD_MAT_TRANSFORM: return 80;
    case CMD_PERSPECTIVE: case CMD_VEC_SCALE: return 16;
    case CMD_VEC_NORMALIZE: case CMD_VEC_LEN: return 12;
    case CMD_MAT_ROTX: case CMD_MAT_ROTY: case CMD_MAT_ROTZ: return 1;
    case CMD_MAT_MUL: return 128;
    case CMD_MAT_SCALE: case CMD_MAT_TRANSLATE: return 12;
    case CMD_TRI_FLAT: case CMD_TRI_OUTLINE: case CMD_GFX_TRIANGLE: return 14;
    case CMD_TRI_FLAT_Z: return 20;
    case CMD_TRI_TEXTURED: return 18;
    case CMD_TRI_TEXTURED_Z: return 24;              // x y z (2 each) u v (1 each), three times
    case CMD_SPAN_DRAW: case CMD_LINE_3D: case CMD_GFX_SPRITE: return 14;
    case CMD_BILLBOARD: case CMD_GFX_FILL: case CMD_GFX_LINE: case CMD_GFX_RECT: return 10;
    case CMD_GFX_BLIT: case CMD_GFX_SCROLL: return 12;
    case CMD_GFX_CLS: return 2;
    case CMD_GFX_PIXEL: return 6;
    case CMD_GFX_CIRCLE: case CMD_GFX_CIRCLE_FILL: case CMD_GFX_HLINE: case CMD_GFX_VLINE: return 8;
    case CMD_FP_ROUND: case CMD_FP_FLOOR: case CMD_FP_CEIL: case CMD_FP_FRAC: return 4;
    case CMD_FP_FROM_INT: return 2;
    case CMD_FP_MIN: case CMD_FP_MAX: return 8;
    case CMD_MEM_WRITE: case CMD_MEM_READ: return 5;    // the header; MEM_WRITE adds its data
    case CMD_SONG_PLAY: return 6;
    case CMD_INFLATE: return 9;
    case CMD_BUS_PUT: case CMD_BUS_GET: return 8;
    case CMD_BUS_FILL: return 6;
    case CMD_BUS_LOOK: return 0;
    case CMD_BUS_SHOW: return 2;
    case CMD_SONG_SPACE: return 3;
    case CMD_SCOPE: return 10;
    case CMD_SONG_STOP: case CMD_SONG_STATUS: return 0;
    case CMD_FONT_WRITE: return 3;                      // header (variable)
    case CMD_FONT_SAVE: return 1;
    case CMD_GTEXT: return 11;                          // header (variable): x y fg bg font size len
    case CMD_CTEXT: return 10;                          // header (variable): mode x y ink bg font size len
    case CMD_SPR_DEF: return 4;
    case CMD_SPR_ROW: return 3;                         // header (variable)
    case CMD_SPR_MAP: case CMD_OBJ_HIT: return 2;
    case CMD_OBJ_VEL: return 13;
    case CMD_OBJ_POS: return 1;
    case CMD_SPR_PUT: case CMD_OBJ_SET: return 6;
    case CMD_OBJ_DRAW: case CMD_CANVAS_DIRTY: return 1;
    case CMD_FRACTAL_SET: return 9;
    case CMD_FRACTAL_VIEW: return 12;
    case CMD_FRACTAL_RESET: case CMD_FRACTAL_GET: case CMD_CANVAS_TOUCH: case CMD_DRAW_RESET: case CMD_GFX_FLIP: return 0;
    case CMD_GFX_DBUF: return 1;
    case CMD_FRACTAL_ZOOM: return 5;
    case CMD_FRACTAL_DRAW: return 3;
    case CMD_FRACTAL_IMAGE: return 12;
    case CMD_SURFACE: return 4;
    case CMD_PACK_COLOURS: return 1;                    // header (variable)
    case CMD_IMAGE_PACK: return 13;
    case CMD_OVERLAY: return 14;
    case CMD_OVERLAY_NEW: case CMD_OVERLAY_GET: case CMD_OVERLAY_OWNERS: return 0;
    case CMD_OVERLAY_FREE: case CMD_ENGINE: return 1;
    case CMD_OVERLAY_OPEN: return 2;
    case CMD_FILM_OPEN: case CMD_FILM_STATUS: return 0;
    case CMD_FILM_DATA: return 2;                       // header (variable)
    case CMD_FILM_SHOW: case CMD_PROG_SHOW: return 12;
    case CMD_PROG_OPEN: return 1;                       // header (variable)
    case CMD_PROG_KEY: return 2;
    case CMD_PROG_STATUS: return 0;
    case CMD_PROG_CTRL: return 1;
    case CMD_PROG_PUT: return 3;                        // header (variable)
    case CMD_FILM_CTRL: case CMD_PICTURE_CTRL: return 4;
    case CMD_PICTURE_OPEN: return 3;
    case CMD_PICTURE_DATA: return 2;                    // header (variable)
    case CMD_PICTURE_DRAW: return 26;
    case CMD_PICTURE_STATUS: return 0;
    case CMD_FRACTAL_SMOOTH: return 3;                  // header (variable)
    case CMD_FRACTAL_PALETTE: return 3;                 // header (variable)
    case CMD_MODEL_DRAW: return 16;
    case CMD_MODEL_DEF: return 3;                       // header (variable)
    case CMD_MODEL_FACES: return 3;                     // header (variable)
    case CMD_GFX_SCROLL_XY: return 5;
    case CMD_P_SETUP: return 0;
    case CMD_P_SHAPE: return 4;
    case CMD_P_NAMES: case CMD_P_TEXT: return 4;        // header (variable)
    case CMD_P_FILL: case CMD_H_SPR: return 7;
    case CMD_H_SHAPE: case CMD_H_HIT: case CMD_CON_SET: return 2;
    case CMD_CON_CHAR: case CMD_CON_CLEAR: return 5;
    case CMD_CON_SCROLL: return 6;
    case CMD_CON_CURSOR: return 3;
    case CMD_H_VEL: return 13;
    case CMD_SPR_GRAB: return 8;
    case CMD_H_MOVE: return 0;
    case CMD_VMATH: return 4;                           // header (variable)
    case CMD_MODEL_UV: return 3;                        // header (variable)
    case CMD_TEX_DEF: return 3;
    case CMD_TEX_GRAB: return 5;
    case CMD_TEX_MIP: return 2;
    case CMD_TEX_ANIM: return 3;
    case CMD_TEX_SCROLL: return 5;
    case CMD_DRAW_MODE: case CMD_LIST_BEGIN: case CMD_LIST_RUN: return 1;
    case CMD_LIST_END: return 0;
    case CMD_LIST_POKE: return 4;                       // header (variable)
    case CMD_W_SPRITEX: return 17;
    case CMD_W_PLANE: return 19;
    case CMD_W_SKYLAYER: return 13;
    case CMD_W_SKYTEX: return 0;
    case CMD_W_OPTIONS: return 1;
    case CMD_W_TINT: return 2;
    case CMD_W_DECAL: return 13;
    case CMD_W_GRID: return 4;
    case CMD_W_DRAWV: return 2;
    case CMD_MAP_DEF: return 8;
    case CMD_MAP_WRITE: return 3;                       // header (variable)
    case CMD_MAP_KIND: return 2;
    case CMD_MAP_MOVE: return 10;
    case CMD_MAP_SIGHT: case CMD_MAP_RAY: return 8;
    case CMD_MAP_FLOW: case CMD_MAP_GET: return 4;
    case CMD_MAP_DIRS: return 1;                        // header (variable)
    case CMD_ACT_SET: return 20;
    case CMD_ACT_VEL: return 7;
    case CMD_ACT_DRAW: case CMD_PS_DRAW: return 0;
    case CMD_ACT_GET: return 1;
    case CMD_PS_EMIT: return 12;
    case CMD_WG_DEF: return 5;
    case CMD_WG_GO: return 9;
    case CMD_WG_GET: return 1;
    case CMD_WT_DEF: return 9;
    case CMD_WT_TILE: return 8;
    case CMD_WT_EYE: return 27;
    case CMD_W_ORIGIN: return 13;
    case CMD_WT_DRAW: return 1;
    case CMD_WT_HEIGHT: return 8;
    case CMD_WT_PALETTE: return 3;
    case CMD_WS_DEF: case CMD_WS_PUT: return 5;
    case CMD_WS_HIT: return 6;
    case CMD_WT_NEED: case CMD_WS_NEED: case CMD_WS_DRAW: return 0;
    case CMD_RT_STOP: case CMD_RT_DEFAULT: case CMD_RT_STATUS: return 0;
    case CMD_RT_SPHERE: return 10;
    case CMD_RT_MATERIAL: return 5;
    case CMD_RT_CAMERA: return 14;
    case CMD_RT_LIGHT: return 8;
    case CMD_RT_DRAW: return 10;
    case CMD_RT_TARGET: return 1;
    case CMD_RT_PALETTE: return 17;
    case CMD_RT_SCENE: return 7;
    case CMD_RT_VIEW: return 9;
    case CMD_RT_PART: return 8;
    case CMD_RT_PICK: return 21;
    case CMD_RT_WIRE: return 23;
    case CMD_TRI_PERSP: return 32;
    case CMD_W_VERTS: case CMD_W_FACES: return 3;       // header (variable)
    case CMD_W_COLOURS: return 2;                       // header (variable)
    case CMD_W_SKY: return 4;                           // header (variable)
    case CMD_W_CAMERA: return 21;
    case CMD_W_DRAW: return 4;
    case CMD_W_MODEL: return 13;
    case CMD_W_PATH: return 4;                          // header (variable)
    case CMD_W_PMODEL: return 14;
    case CMD_W_PCAMERA: return 23;
    case CMD_W_SPRITE: return 11;
    case CMD_W_PSPRITE: return 12;
    case CMD_W_RAY: return 19;                          // header (variable)
    case CMD_W_PROJECT: case CMD_W_MODELS: case CMD_W_PARTS: case CMD_W_LINES: return 1;   // header (variable)
    case CMD_W_RECOLOUR: return 2;                      // header (variable)
    default: return 0;                                  // unknown: nothing to wait for
    }
}

// A command whose length its first bytes give: how many header bytes, then the whole length
static int var_header(int op) {
    switch (op) {
    case CMD_MEM_WRITE: return 5;
    case CMD_FONT_WRITE: case CMD_SPR_ROW: return 3;
    case CMD_GTEXT: return 11;
    case CMD_CTEXT: return 10;
    case CMD_MODEL_DEF: case CMD_MODEL_FACES: return 3;
    case CMD_P_NAMES: case CMD_P_TEXT: return 4;
    case CMD_VMATH: return 4;
    case CMD_MODEL_UV: return 3;
    case CMD_W_VERTS: case CMD_W_FACES: return 3;
    case CMD_W_COLOURS: return 2;
    case CMD_W_SKY: return 4;
    case CMD_W_PATH: return 4;
    case CMD_MAP_WRITE: return 3;
    case CMD_MAP_DIRS: return 1;
    case CMD_LIST_POKE: return 4;
    case CMD_FRACTAL_PALETTE: case CMD_FRACTAL_SMOOTH: return 3;
    case CMD_PACK_COLOURS: case CMD_PROG_OPEN: return 1;
    case CMD_W_RAY: return 19;
    case CMD_W_PROJECT: case CMD_W_MODELS: case CMD_W_PARTS: case CMD_W_LINES: return 1;
    case CMD_W_RECOLOUR: return 2;
    case CMD_HELP: case CMD_PROG_PUT: return 3;
    case CMD_FILM_DATA: case CMD_PICTURE_DATA: return 2;
    default: return 0;
    }
}
static uint32_t vmath_inputs(int fn, int d, uint32_t n);
static uint32_t var_total(int op, const uint8_t *h) {
    switch (op) {
    case CMD_MEM_WRITE: return 5u + (uint32_t)(h[3] | h[4] << 8);
    case CMD_FILM_DATA: case CMD_PICTURE_DATA: return 2u + (uint32_t)(h[0] | h[1] << 8);
    case CMD_PROG_OPEN: return 1u + h[0];
    case CMD_PROG_PUT: return 3u + (uint32_t)(h[1] | h[2] << 8);
    case CMD_FONT_WRITE: return 3u + (h[2] ? h[2] : 256u) * 8u;
    case CMD_SPR_ROW: return 3u + h[2];
    case CMD_GTEXT: return 11u + h[10];
    case CMD_CTEXT: return 10u + h[9];
    case CMD_MODEL_DEF: return 3u + h[1] * 3u + h[2] * 2u;
    case CMD_MODEL_FACES: return 3u + h[1] * 6u;
    case CMD_P_NAMES: return 4u + h[3] * 2u;
    case CMD_P_TEXT: return 4u + h[3];
    case CMD_VMATH: return 4u + 5u * vmath_inputs(h[0] & 0x7F, h[1], (uint32_t)(h[2] | h[3] << 8));
    case CMD_MODEL_UV: return 3u + h[2] * 8u;
    case CMD_W_VERTS: return 3u + h[2] * 6u;
    case CMD_W_FACES: return 3u + h[2] * WF_SIZE_BYTES;
    case CMD_W_SKY: return 4u + h[0] + h[1];
    case CMD_W_PATH: return 4u + h[3] * 10u;
    case CMD_FRACTAL_PALETTE: return 3u + h[1];
    case CMD_FRACTAL_SMOOTH: return 3u + h[0] * 2u;
    case CMD_PACK_COLOURS: return 1u + h[0] * 2u;
    case CMD_W_RAY: return 19u + h[18] * 8u;
    case CMD_W_PROJECT: return 1u + h[0] * 6u;
    case CMD_W_MODELS: return 1u + h[0] * 14u;
    case CMD_W_RECOLOUR: case CMD_W_COLOURS: return 2u + h[1] * 2u;
    case CMD_HELP: return 3u + h[2];
    case CMD_W_PARTS: return 1u + h[0] * 8u;
    case CMD_W_LINES: return 1u + h[0] * 13u;
    case CMD_MAP_WRITE: return 3u + h[2];
    case CMD_MAP_DIRS: return 1u + h[0] * 4u;
    case CMD_LIST_POKE: return 4u + h[3];
    default: return 0;
    }
}

// ---------------------------------------------------------------- the timing model (emulator)
// On the card a command takes the RP2350's time; in the emulator, the PC's (none, to the CPC).
// UB_TIMING_MODEL charges each command the card's own time, measured by the card's bench
// (copro_timing.h, fitted from it by emulator-tests/fit_timing.py): the coprocessor stays BUSY,
// and its results stay hidden, until the card would have finished. Core 0 shares its time with
// the DVI picture, a line at a time: a command that finds the card idle waits half a line (core
// 0 is in the middle of one), and the pictures finish only as fast as the lines left over allow
// (copro_tm_display_frame: GFX_FLIP waits for those, as on the card).
// Set CPCSE_ULTRABOOST_FAST=1 for the old instant card.
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
#include <stdlib.h>
#include "copro_timing.h"
// measured on the card (the console's "load"): a DVI line drawn from the V9990, with its
// picture on (|GFX's B1, the fast line drawer: V9990::renderLine332) and off, and a V9990 step
// between lines
#define TM_DVI_LINE_ON_US   21.9                // (at 384 MHz, both B1 pages in SRAM: the console's "dvitime")
#define TM_DVI_LINE_OFF_US  2.8
#define TM_V9990_STEP_US    1.0
#define TM_IDLE_START_US    1.0                 // a command's start, the picture still (the main loop)
// The HDMI scan-out interrupt's share of core 0 (the console's "dvistat"): the V9990's picture at
// 720x576 (as when the bench ran: its times have it in), 640x480 and 800x600; the CPC's screen,
// its lines drawn in the interrupt (24-26 us each, 14,400 a second, 17,400 at 800x600), at the
// same three. Measured on the card (2026-11-29). Every command takes longer by the difference.
#define TM_DVI_SHARE_BENCH  0.106               // (with the sound's packets in every line: 0.012 without, before them)
static double tm_dvi_share(void) {
    static const double cpc[DVI_OUTPUTS] = { 0.387, 0.366, 0.506, 0.571, 0.571, 0.688, 0.477, 0.688 },
        more_at[DVI_OUTPUTS] = { 0, -0.06, 0.08, 0.131, 0.131, 0.207, 0.05, 0.207 };     // (2026-12-12; the second 2027-01-01, against 720x576's: 6 and 7 by their lines a second)
    const unsigned o = cpcvid_output < DVI_OUTPUTS ? cpcvid_output : 0;
    if (cpcvid_screen) return cpc[o] + 0.046;                   // (its packets and lines' heads besides: 2027-01-01)
    // the V9990's pictures by kind, each at 720x576 ("dvistat", 2027-01-01: the interrupt, and the rows made live outside it);
    // the other outputs by their difference
    const double more = more_at[o];
    if (v9990_overlays_on()) return more + 0.31;                // 32768-colour windows on the 16-colour desktop
    switch (v9990_depth()) {
    case 0: return more + TM_DVI_SHARE_BENCH;                   // 256 colours
    case 1: case 2: return more + 0.212;                        // 320 dots at 16 bits; by the palette
    case 3: if (v9990_bits_per_dot() == 16) return more + 0.33; // 512 dots at 16 bits
            if (v9990_bits_per_dot() == 8) return more + 0.57;  // YJK, YUV
    }
    const int w = v9990_across();                               // SymbOS's: 512 and 768 across; 384 and 1024
    return more + (w < 500 || w > 1000 ? 0.344 : 0.248);
}
// The bench (copro_timing.h) ran at 384 MHz (2026-12-06); the firmware runs at SYS_CLOCK_KHZ
// (main.c: 384 MHz). The table's times are scaled to that clock.
#define TM_BENCH_MHZ        384.0
#define TM_CARD_MHZ         384.0
// A fractal row (FRACTAL_DRAW's job), from the card's "fbench" (2026-12-06, the five types at 64
// and 256 iterations, within 6%): 0.31 us a dot, and an iteration 0.057 us (Mandelbrot, Julia,
// Tricorn) or 0.081 us (Burning Ship, cubic: more to work out)
static const double tm_fractal_us[5][2] = { { 0.47, 0.063 }, { 0.51, 0.0637 }, { 0.43, 0.088 }, { 0.43, 0.061 }, { 0.417, 0.0815 } };     // a dot, an iteration ("fbench", 2027-01-01)
#define TM_FRACTAL_ROW_US(cols, iters, type) (10.0 + tm_fractal_us[(type) < 5 ? (type) : 0][0] * (cols) + tm_fractal_us[(type) < 5 ? (type) : 0][1] * (iters))
static int tm_on = -1;                          // -1: not looked at yet
static double list_us;                          // LIST_RUN: its commands' times, summed
static long long tm_until;                      // hal_now_cycles (1/4 us): busy until then
// Each command handed to core 0: where it starts in cmdq, and when the card starts it if the
// card had nothing else to do then (-1: after the commands before it, at tm_until). Core 0
// takes a command only at that time, so the queue fills (QFULL, HIGH) as on the card.
#define TM_ARRIVALS 2048u
static uint32_t tm_arr_pos[TM_ARRIVALS];
static long long tm_arr_start[TM_ARRIVALS];
static uint32_t tm_arr_w, tm_arr_r;
static long long tm_last;                       // the DVI's lines, counted up to then
static double tm_lines, tm_owed_us;             // DVI lines drawn; coprocessor time not yet taken off
static long long tm_start_at;                   // when the card started the command being charged
#if !(defined(UB_DEVICE) && UB_DEVICE)
// CPCSE_UB_RECORD=file: every command recorded as it arrives (1, the time in us, op, length (2),
// its bytes) and as the card's model runs it (2, the start in us, the us charged as a float, op):
// the stream the card's console "replay" times on the card (tools: emulator-tests/ub_stream.py)
#include <stdio.h>
static FILE *rec_f;
static int rec_on = -1;
static bool rec_open(void) {
    if (rec_on < 0) { const char *e = getenv("CPCSE_UB_RECORD"); rec_f = e && *e ? fopen(e, "wb") : 0; rec_on = rec_f != 0; }
    return rec_on > 0;
}
static void rec_u32(uint32_t v) { const uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }; fwrite(b, 1, 4, rec_f); }
#endif
static uint32_t tm_seen;                        // v9990_changes last seen, and when it moved
static long long tm_changed;
static bool tm_enabled(void) {
    if (tm_on < 0) { const char *e = getenv("CPCSE_ULTRABOOST_FAST"); tm_on = !(e && *e && *e != '0'); }
    return tm_on != 0;
}
static bool tm_busy(void) { return tm_enabled() && hal_now_cycles() < tm_until; }
static void tm_dvi(void) {                      // the DVI lines core 0 has had time for since
    const long long now = hal_now_cycles();
    double free_us = (double)(now - tm_last) / 4.0 - tm_owed_us;
    tm_last = now;
    if (free_us < 0) { tm_owed_us = -free_us; free_us = 0; } else tm_owed_us = 0;
    const double line = (v9990_get_reg(8) & 0x80) ? TM_DVI_LINE_ON_US : TM_DVI_LINE_OFF_US;
    tm_lines += free_us / (line + TM_V9990_STEP_US);
}
uint32_t copro_tm_display_frame(void) { tm_dvi(); return (uint32_t)(tm_lines / 240.0); }
bool copro_tm_active(void) { return tm_enabled(); }
bool copro_tm_core0_busy(void) { return tm_busy(); }          // (v9990_port.cpp: core 1 draws then)
// a command just run: op, its first operand bytes, the work it did -> the card's time
static uint16_t ws_n;                           // (copro_terrain.inc: the scenery's blocks)
static double tm_cost(uint8_t op, const uint8_t *a, const copro_work_t *w) {
    if (op == CMD_VMATH) {
        const int fn = a[0] & 0x7F;
        const unsigned n = (unsigned)(a[2] | a[3] << 8);
        if (fn == VM_MXFORMN) return COPRO_MXFORMN_US(n);
        if (fn == VM_MPROJ) return COPRO_MPROJ_US(n);
        return copro_vm_us[fn] > 0 ? copro_vm_us[fn] : COPRO_VM_US;
    }
    const double sdots = (double)w->dots + w->reads - w->pdots;
    if (op == CMD_W_DRAW || op == CMD_W_MODEL || op == CMD_W_SKY || op == CMD_W_PMODEL || op == CMD_W_SPRITE || op == CMD_W_PSPRITE
        || op == CMD_W_RAY || op == CMD_W_MODELS || op == CMD_W_PARTS || op == CMD_W_LINES) {
        // fitted to the card's "wbench" (2026-12-06, 384 MHz, after the speed-ups: the lazy Z clear,
        // Z stores by DMA, the vertex window; four views of a textured world and a flat model,
        // within 4%): a face looked at 4.9 us (its corners turned, lit, clipped, its triangles set
        // up), a run of dots written 2.5 us, a Z-tested dot 0.071 us and 0.088 more for its
        // texel; the sky 0.50 us a sample and its spans as GFX_FILL's
        // W_RAY, W_LINES, W_PARTS and W_MODELS from the card's bench too (2026-12-07): a face tried
        // by a ray 1.6 us; a line's dot 1.36 us (Z-tested on its own); a particle 3.9 us and a model
        // in a batch 70 us more than its faces, runs and dots
        // and from SPEEDWAY's own frames replayed on the card (2026-12-07, hardware/tools/ubsend.ps1
        // and the console's "replay"): a model put on a path 170 us more (the place, its banking,
        // a 56-vertex car turned), a billboard on a path 190 us more than its dots, the sky's samples
        // 0.60 us, and the world's faces 6 % more than the bench's flat grid
        double us;
        // (BD16, and models of many small faces: COAST FLYER's own frames replayed on the card, 2026-12-25: the sky
        // 0.113 us a dot, other dots 0.05 more, a model's corner past the 8th 9 us)
        if (op == CMD_W_SKY) us = 10.0 + 0.60 * w_tm_evals + (fd_bpp == 16 ? 0.113 : 0.00515) * sdots;
        else if (op == CMD_W_RAY) us = 10.0 + 1.6 * w_tm_faces + 1.0 * a[18];
        else if (op == CMD_W_LINES) us = 10.0 + 1.36 * w->pdots + 2.0 * a[0];
        else {
            us = 10.0 + 4.94 * w_tm_faces + 2.5 * w->spans + 0.0708 * sdots + 0.0881 * w->texels;
            if (op == CMD_W_PARTS) us += 3.9 * a[0];
            if (op == CMD_W_MODELS) us += 70.0 * a[0];
            if (op == CMD_W_PMODEL) us += 170.0;
            if (op == CMD_W_PSPRITE) us += 190.0;
            if (op == CMD_W_SPRITE) us += 95.0;
            if (op == CMD_W_DRAW) us *= 1.06;
            if (op == CMD_W_MODEL && w_tm_verts > 8) us += 9.0 * (w_tm_verts - 8);
            if (fd_bpp == 16) us += 0.05 * sdots;
        }
        w_tm_verts = 0;
        w_tm_tris = w_tm_faces = w_tm_evals = 0;
        return us;
    }
    if (op == CMD_LIST_RUN) return 5.0 + list_us;
    // the 3D world's newer commands (copro_world2.inc): the world's costs for their faces, runs,
    // dots and texels; a plane's row or a sky layer's sample as a sky sample; the grid's walks and
    // the flow by their cells (estimates until the card's bench has them)
    if (op == CMD_W_SKYTEX) {                   // (COAST FLYER's replay, 2026-12-25: a sample's atan2f and root 2.95 us)
        const double us = 10.0 + 2.95 * w_tm_evals + 0.020 * w->texels + 1.0 * w->spans + (fd_bpp == 16 ? 0.425 : 0.00515) * sdots;
        w_tm_tris = w_tm_faces = w_tm_evals = 0;
        return us;
    }
    if (op == CMD_W_SPRITEX || op == CMD_W_PLANE || op == CMD_W_DRAWV || op == CMD_ACT_DRAW || op == CMD_PS_DRAW) {
        double us = 10.0 + 4.94 * w_tm_faces + 2.5 * w->spans + 0.0708 * sdots + 0.0881 * w->texels + 0.60 * w_tm_evals;
        if (op == CMD_W_SPRITEX) us += w_tm_spr ? 95.0 : 2.0;   // (one behind the eye or past the haze: passed over)
        w_tm_spr = 0;
        if (op == CMD_W_DRAWV) us *= 1.06;
        w_tm_tris = w_tm_faces = w_tm_evals = 0;
        return us;
    }
    // the ground and its scenery: the world's costs for triangles, runs, dots and texels; a corner
    // of a ring 0.6 us (two PSRAM reads, its turn to the camera), a cell's two colours 6 us
    // (its heights and kinds from PSRAM). From COAST FLYER's replay (2026-12-25, within 5%): a run 3.2 us
    // more than the world's (the scenery's small faces 5.6: their Z rows come from PSRAM each time); in BD16 a blended
    // dot 0.485 us and 0.335 where its colour is worked out (each dot, or one of two)
    if (op == CMD_WT_DRAW || op == CMD_WS_DRAW) {
        const double us = 10.0 + (op == CMD_WT_DRAW ? 0.6 * w_tm_verts : 0.4 * 32) + 1.06 * (4.94 * w_tm_faces + 2.5 * w->spans + 0.0708 * sdots + 0.0881 * w->texels)
                        + (op == CMD_WT_DRAW ? 3.2 : 5.6) * w->spans
                        + (fd_bpp == 16 ? 45.0 : 6.0) * w_tm_evals      // (a cell of the colour map: 16 texels)
                        + (fd_bpp != 16 ? 0.0 : op == CMD_WS_DRAW ? 0.04 * sdots : 0.485 * sdots + 0.242 * w->texels);
#if !(defined(UB_DEVICE) && UB_DEVICE)
        { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_WT_DBG"); dbg = e ? atoi(e) : 0; }
          if (dbg > 0) { dbg--; printf("[wt] op %02X: %.0f us: %u faces %u triangles %u runs %.0f dots %u texels %u corners %u cells made\n", op, us, w_tm_faces, w_tm_tris, (unsigned)w->spans, sdots, (unsigned)w->texels, w_tm_verts, w_tm_evals); } }
#endif
        w_tm_tris = w_tm_faces = w_tm_evals = w_tm_verts = 0;
        return us;
    }
    if (op == CMD_WT_EYE || op == CMD_W_ORIGIN) return 12.0;
    if (op == CMD_WT_NEED) return 25.0;
    if (op == CMD_WT_HEIGHT) return 6.0;
    if (op == CMD_WS_NEED) return 10.0 + 1.0 * (ws_n < 256 ? ws_n : 256);
    if (op == CMD_WS_HIT) { const double us = 15.0 + 3.7 * w_tm_faces; w_tm_faces = 0; return us; }
    if (op == CMD_W_TINT) return 20.0 + 0.012 * w->reads + 0.00515 * sdots;
    if (op == CMD_W_GRID) return 20.0 + 0.05 * w->mem;
    if (op == CMD_TEX_MIP) return 10.0 + 0.04 * w->mem;
    if (op == CMD_MAP_FLOW) return 30.0 + 0.4 * 64 * 64;
    if (op == CMD_MAP_DIRS) return 5.0 + 3.0 * a[0];
    if (op == CMD_MAP_MOVE || op == CMD_MAP_SIGHT || op == CMD_MAP_RAY) return 8.0;
    if (op == CMD_W_DECAL || op == CMD_WG_DEF) return 10.0 + 0.2 * w->mem;
    if (op == CMD_W_PCAMERA) return 26.5;          // (SPEEDWAY's replay: a place on a path and the camera)
    if (op == CMD_RT_SCENE) return 100.0 + 1.0 * w->mem;       // (an estimate: loops read their text again)
    if (op == CMD_IMAGE_PACK) return 20.0 + 0.25 * w->reads;   // (an estimate: not measured on the card yet)
    if (op == CMD_ZBUF_CLEAR && w->mem == 0) return 9.7;   // (the lazy clear: its rows emptied)
    double scale = 1.0;
    if (op == CMD_GTEXT && (a[9] & 15) >= 3) scale = 1.45;   // (big text: SPEEDWAY's replay, size 3)
    for (unsigned i = 0; i < sizeof copro_costs / sizeof copro_costs[0]; i++)
        if (copro_costs[i].op == op) {
            const copro_cost_t *c = &copro_costs[i];
            return scale * (c->base_us + c->pdot_us * w->pdots + c->sdot_us * sdots + c->span_us * w->spans
                 + c->canvas_us * w->canvas + c->mem_us * w->mem + c->tex_us * w->texels);
        }
    return COPRO_BASE_US + COPRO_PDOT_US * w->pdots + COPRO_SDOT_US * sdots + COPRO_SPAN_US * w->spans
         + COPRO_CANVAS_US * w->canvas + COPRO_MEM_US * w->mem + COPRO_TEX_US * w->texels;
}
static void tm_charge(uint8_t op, const uint8_t *a, const copro_work_t *before) {
    if (!tm_enabled()) return;
    copro_work_t w;
    w.dots = copro_work.dots - before->dots; w.reads = copro_work.reads - before->reads; w.spans = copro_work.spans - before->spans;
    w.mem = copro_work.mem - before->mem; w.texels = copro_work.texels - before->texels;
    w.canvas = copro_work.canvas - before->canvas; w.pdots = copro_work.pdots - before->pdots;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    {   // CPCSE_UB_WORK=file: the 3D commands' work, a line each, to fit their times to the card's "replay"
        static FILE *wf; static int on = -1;
        if (on < 0) { const char *e = getenv("CPCSE_UB_WORK"); wf = e && *e ? fopen(e, "w") : 0; on = wf != 0; }
        if (on && op >= 0x88) fprintf(wf, "%lld %02X faces %u tris %u evals %u verts %u runs %.0f dots %.0f texels %.0f pdots %.0f\n", tm_start_at / 4, op, (unsigned)w_tm_faces,
                          (unsigned)w_tm_tris, (unsigned)w_tm_evals, (unsigned)w_tm_verts, (double)w.spans, (double)w.dots + w.reads - w.pdots, (double)w.texels, (double)w.pdots);
    }
#endif
    const double us = tm_cost(op, a, &w) * (TM_BENCH_MHZ / TM_CARD_MHZ) * (1.0 - TM_DVI_SHARE_BENCH) / (1.0 - tm_dvi_share());
    copro_op_us[op] += us;
    tm_until = tm_start_at + (long long)(us * 4.0);
#if !(defined(UB_DEVICE) && UB_DEVICE)
    if (rec_open()) { const float f = (float)us; fputc(2, rec_f); rec_u32((uint32_t)(tm_start_at / 4)); fwrite(&f, 4, 1, rec_f); fputc(op, rec_f); }
#endif
    tm_owed_us += us;
}
// A command handed to core 0 (command_complete): when the card starts it. Idle (nothing queued
// before it, the last one finished): when core 0 next looks (dvi.c, v9990_port.cpp).
static void tm_arrived(uint32_t at, bool queue_empty) {
    if (!tm_enabled()) return;
    const long long now = hal_now_cycles();
    long long start = -1;
    if (queue_empty && now >= tm_until) {
        tm_dvi();
        const double line = (v9990_get_reg(8) & 0x80) ? TM_DVI_LINE_ON_US : TM_DVI_LINE_OFF_US;
        const uint32_t ch = v9990_changes();
        if (ch != tm_seen) { tm_seen = ch; tm_changed = now; }
        // the DVI drawer runs only for a picture after the last change: then half a line's wait,
        // else about a microsecond (the main loop going round)
        // (the CPC's screen on HDMI: the V9990's picture is not drawn at all)
        const bool drawing = !cpcvid_screen && now - tm_changed < (long long)(2.0 * 240.0 * (line + TM_V9990_STEP_US) * 4.0);
        start = now + (long long)((drawing ? line / 2.0 : TM_IDLE_START_US) * 4.0);
    }
    if (tm_arr_w - tm_arr_r >= TM_ARRIVALS) tm_arr_r++;   // (more commands than kept: the oldest goes)
    tm_arr_pos[tm_arr_w % TM_ARRIVALS] = at;
    tm_arr_start[tm_arr_w % TM_ARRIVALS] = start;
    tm_arr_w++;
}
static long long tm_scope;                      // the scope's lines take core 0 until then
// Core 0 may start the command at `at` now: its start time is due. Sets tm_start_at.
static bool tm_due(uint32_t at) {
    if (!tm_enabled()) return true;
    long long start = tm_until > tm_scope ? tm_until : tm_scope;
    while (tm_arr_r != tm_arr_w && tm_arr_pos[tm_arr_r % TM_ARRIVALS] != at) tm_arr_r++;   // (dropped ones)
    if (tm_arr_r != tm_arr_w && tm_arr_start[tm_arr_r % TM_ARRIVALS] > start) start = tm_arr_start[tm_arr_r % TM_ARRIVALS];
    if (hal_now_cycles() < start) return false;
    if (tm_arr_r != tm_arr_w) tm_arr_r++;
    tm_start_at = start;
    return true;
}
// The scope drew a few lines: the next command waits for it, results and STATUS don't (core 1 serves them)
static bool tm_scope_busy(void) { return tm_enabled() && hal_now_cycles() < tm_scope; }
static void tm_turn_us(double us) {             // (HDMI's share in it already: a card program's turn)
    if (!tm_enabled()) return;
    tm_scope = hal_now_cycles() + (long long)(us * 4.0);
    tm_owed_us += us;
}
static void tm_scope_us(double us) { if (tm_enabled()) tm_turn_us(us / (1.0 - tm_dvi_share())); }
// A Mandelbrot row just drawn: the card's time for it, from when the last work ended.
static void tm_charge_us(double us) {
    if (!tm_enabled()) return;
    const long long now = hal_now_cycles();
    us *= (1.0 - TM_DVI_SHARE_BENCH) / (1.0 - tm_dvi_share());
    tm_until = (tm_until > now ? tm_until : now) + (long long)(us * 4.0);
    tm_owed_us += us;
}
#else
static bool tm_busy(void) { return false; }
#endif
#if !(defined(UB_TIMING_MODEL) && UB_TIMING_MODEL)
static inline void tm_arrived(uint32_t at, bool queue_empty) { (void)at; (void)queue_empty; }
static inline bool tm_due(uint32_t at) { (void)at; return true; }
static inline void tm_charge_us(double us) { (void)us; }
static inline bool tm_scope_busy(void) { return false; }
static inline void tm_scope_us(double us) { (void)us; }
static inline void tm_turn_us(double us) { (void)us; }
#define TM_FRACTAL_ROW_US(cols, iters, type) 0.0
#endif

// ---------------------------------------------------------------- core 1: the port side
static uint32_t cmdq_free(void) { return CMDQ_SIZE - 1 - ((cmdq_w - cmdq_r) & (CMDQ_SIZE - 1)); }
static void cmdq_put(uint32_t at, uint8_t v) { cmdq[at & (CMDQ_SIZE - 1)] = v; }

static void UB_FAST(publish)(void) {
    // RESULT: the next byte, or 0. STATUS: BUSY while anything is queued or running.
    const bool held = tm_busy();                // (the timing model: the card not finished yet)
    bus_set_read(PORT(COPRO_P_DATA_OUT), !held && resq_r != resq_w ? resq[resq_r & (RESQ_SIZE - 1)] : 0);
    const bool busy = cmdq_r != cmdq_w || executing || held;
    const int st = status_q | (held ? 0 : flags) | (busy ? COPRO_ST_BUSY : COPRO_ST_READY)
                 | (!held && resq_r != resq_w ? COPRO_ST_DATA : 0)
                 | (cmdq_free() < CMDQ_SIZE / 8 ? COPRO_ST_HIGH : 0);
    if (st != staged_status) { staged_status = st; bus_set_read(PORT(COPRO_P_STATUS), (uint8_t)st); }
}

void copro_reset(void) {
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
    tm_arr_r = tm_arr_w;                        // (the timing model: no command waiting)
#endif
    cmdq_w = cmdq_r = 0;
    resq_w = resq_r = 0;
    executing = 0;
    flags = 0;
    cur_op = -1;
    status_q = 0;
    staged_status = -1;
    zbuf_addr = 0x280000; tex_addr = 0x300000;
    zr_all = true;
    zv_on = false; zv_hi_a = 0;                 // (a lazy clear dropped: the program clears again)
    tex_w_log2 = tex_h_log2 = 5;
    vp_x = vp_y = vp_w = vp_h = 0;
    canvas = 0; canvas_ma = 0x3000; canvas_r1 = 40;
    out_format = COPRO_FMT_RAW;
    canvas_new = true;
    ext_reset();
    late_reset();
    engine_want = 0;
    place_out.reset = 1;                        // (copro_reset_3d: core 0's)
    bus_set_read(PORT(COPRO_P_LOCK), 0);
    publish();
}

// The whole command is in: hand it to core 0, or do at once the one that changes core 1's
// state (the canvas: ROM mapping belongs to core 1).
static void UB_FAST(command_complete)(void) {
    if (cur_op == CMD_CPC_CANVAS) {
        const uint8_t rom = cmdq[(cur_start + 3) & (CMDQ_SIZE - 1)];
        const uint8_t width = cmdq[(cur_start + 4) & (CMDQ_SIZE - 1)];
        canvas = rom_canvas(rom);
        canvas_new = true;
        canvas_r1 = width ? width : 40;
        if (!canvas) status_q |= COPRO_ST_OVF;  // no free ROM slot
    } else {
        cmdq_put(cur_start + 1, (uint8_t)cur_need);
        cmdq_put(cur_start + 2, (uint8_t)(cur_need >> 8));
        tm_arrived(cur_start, cmdq_r == cur_start);   // (the timing model: when the card starts it)
#if !(defined(UB_DEVICE) && UB_DEVICE) && defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
        if (rec_open()) {
            fputc(1, rec_f); rec_u32((uint32_t)(hal_now_cycles() / 4)); fputc(cur_op, rec_f);
            fputc((int)(cur_need & 255), rec_f); fputc((int)(cur_need >> 8), rec_f);
            for (uint32_t i = 0; i < cur_need; i++) fputc(cmdq[(cur_start + 3 + i) & (CMDQ_SIZE - 1)], rec_f);
        }
#endif
        cmdq_w = cur_start + 3 + cur_need;      // now core 0 may take it
    }
    cur_op = -1;
}

// A new opcode. A command still short of operands is dropped (its bytes were never handed on).
static void UB_FAST(start_command)(uint8_t op) {
    splash_on = false;                          // (the CPC uses the card: the start-up screen is done)
    cur_op = op;
    cur_need = (uint32_t)fixed_len(op);
    cur_have = 0;
    cur_start = cmdq_w;
    if (cmdq_free() < 3 + cur_need) { status_q |= COPRO_ST_QFULL; cur_op = -1; return; }
    cmdq_put(cur_start, op);
    if (cur_need == 0) command_complete();
}

static void UB_FAST(operand)(uint8_t v) {
    if (cur_op < 0) return;                     // no command: ignored
    const int hl = var_header(cur_op);
    if (hl && (int)cur_have < hl) {
        cur_hdr[cur_have] = v;
        if ((int)cur_have == hl - 1) {          // the header says how much follows
            const uint32_t total = var_total(cur_op, cur_hdr);
            if (total + 3 >= CMDQ_SIZE) { status_q |= COPRO_ST_QFULL; cur_op = -1; return; }
            cur_need = total;
        }
    }
    if (cmdq_free() < 3 + cur_need) { status_q |= COPRO_ST_QFULL; cur_op = -1; return; }
    cmdq_put(cur_start + 3 + cur_have, v);
    cur_have++;
    if (cur_have >= cur_need) command_complete();
}

void UB_FAST(copro_write)(uint8_t p, uint8_t data) {
    switch (p) {
    case COPRO_P_CMD:     start_command(data); break;
    case COPRO_P_DATA_IN: operand(data); break;
    case 0x4: zbuf_addr = (zbuf_addr & 0xFFFF00) | data; break;
    case 0x5: zbuf_addr = (zbuf_addr & 0xFF00FF) | (uint32_t)data << 8; break;
    case 0x6: zbuf_addr = (zbuf_addr & 0x00FFFF) | (uint32_t)data << 16; break;
    case 0x7: tex_addr = (tex_addr & 0xFFFF00) | data; break;
    case 0x8: tex_addr = (tex_addr & 0xFF00FF) | (uint32_t)data << 8; break;
    case 0x9: tex_addr = (tex_addr & 0x00FFFF) | (uint32_t)data << 16; break;
    case COPRO_P_LOCK: bus_set_read(PORT(COPRO_P_LOCK), data); break;
    default: break;
    }
    publish();
}

void UB_FAST(copro_after_read)(uint8_t p) {
    if (p == COPRO_P_DATA_OUT && resq_r != resq_w && !tm_busy()) resq_r++;
    publish();
}

void UB_FAST(copro_poll)(void) { publish(); }

// ---------------------------------------------------------------- core 0: results
static inline __attribute__((always_inline)) void res8(uint8_t v) {
    if (bench_drop) return;
    if (resq_w - resq_r < RESQ_SIZE - 1) { resq[resq_w & (RESQ_SIZE - 1)] = v; resq_w++; }
    else flags |= COPRO_ST_OVF;
}
static inline __attribute__((always_inline)) void res16(uint16_t v) { res8((uint8_t)v); res8((uint8_t)(v >> 8)); }
static inline __attribute__((always_inline)) void res32(uint32_t v) { res16((uint16_t)v); res16((uint16_t)(v >> 16)); }

// Operand readers over the queued command, one statement each: no C evaluation-order trap
// (v7's "ring_pop() | ring_pop() << 8" could read the two bytes either way round).
static uint32_t arg_at;
static const uint8_t *arg_src;                  // LIST_RUN: the operands from the list (card memory), not cmdq
static inline __attribute__((always_inline)) uint8_t  a8(void)  { return arg_src ? arg_src[arg_at++] : cmdq[arg_at++ & (CMDQ_SIZE - 1)]; }
static inline __attribute__((always_inline)) uint16_t a16(void) { uint16_t lo = a8(); return (uint16_t)(lo | (uint16_t)a8() << 8); }
static inline __attribute__((always_inline)) int16_t  s16(void) { return (int16_t)a16(); }
static inline __attribute__((always_inline)) uint32_t a32(void) { uint32_t lo = a16(); return lo | (uint32_t)a16() << 16; }
static inline __attribute__((always_inline)) int32_t  s32(void) { return (int32_t)a32(); }

// ---------------------------------------------------------------- results in the CPC's formats
// Every value a command returns goes out through out_int (an integer) or out_fix (a 16.16
// fixed-point value, held in 64 bits), in the format CMD_SET_FORMAT chose:
//   RAW   v7's layout: each value its own size, little endian (8, 16 or 32 bits)
//   INT   a Locomotive BASIC integer: 16 bits, two's complement; 16.16 is rounded (half away
//         from zero, as BASIC rounds a real into an integer)
//   REAL  a 5-byte CPC real: 4-byte mantissa 0.1xxx with the sign in bit 31, then the
//         exponent + 128 (0 = the value 0). BASIC's own format: 10 = 00 00 00 20 84.
// Nothing wraps: a value that does not fit its field is clamped to the nearest end and the
// command sets OVF (STATUS b2). All arithmetic is done in 64 bits first.

static void UB_HOT(res_real)(bool neg, uint64_t mag, int frac_bits) {      // value = mag / 2^frac_bits
    if (mag == 0) { for (int i = 0; i < 5; i++) res8(0); return; }
    int len = 64 - __builtin_clzll(mag);                          // significant bits
    const uint64_t m = mag << (64 - len);                         // top bit to bit 63
    uint32_t mant = (uint32_t)(m >> 32);
    if (m & 0x80000000u) {                                        // round to nearest
        mant++;
        if (mant == 0) { mant = 0x80000000u; len++; }             // 0.111..1 rounded up to 1.0
    }
    int exp = 128 + len - frac_bits;
    if (exp > 255) { exp = 255; mant = 0xFFFFFFFFu; flags |= COPRO_ST_OVF; }
    if (exp < 1) { for (int i = 0; i < 5; i++) res8(0); return; } // too small: 0
    mant = (mant & 0x7FFFFFFFu) | (neg ? 0x80000000u : 0);
    res8((uint8_t)mant); res8((uint8_t)(mant >> 8)); res8((uint8_t)(mant >> 16)); res8((uint8_t)(mant >> 24));
    res8((uint8_t)exp);
}

// a double as a 5-byte CPC real (any format but RAW: RAW gives it as 16.16)
static void res_real_d(double v) {     // (flash: once a result, at the CPC's pace; 1.2K of SRAM saved)
    if (out_format != COPRO_FMT_REAL) {
        const double f = v * 65536.0;
        const int64_t i = f > 9.2e18 ? INT64_MAX : f < -9.2e18 ? INT64_MIN : (int64_t)(f + (f >= 0 ? 0.5 : -0.5));
        if (out_format == COPRO_FMT_INT) { const double r = v >= 0 ? v + 0.5 : v - 0.5; res16((uint16_t)(int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r)); }
        else res32((uint32_t)(int32_t)(i > INT32_MAX ? INT32_MAX : i < INT32_MIN ? INT32_MIN : i));
        return;
    }
    // from the IEEE bits (no frexp/ldexp): v = 0.1fff x 2^e with e = E - 1022; the top 32 bits of
    // 1.fff, rounded on the next one (half up), as frexp and ldexp(m, 32) gave
    union { double d; uint64_t u; } b;
    b.d = v;
    const int ex = (int)(b.u >> 52 & 0x7FF);
    if (ex == 0) { for (int k = 0; k < 5; k++) res8(0); return; }   // 0, or too small for a CPC real
    const bool neg = b.u >> 63;
    const uint64_t f = (b.u & 0xFFFFFFFFFFFFFull) | 1ull << 52;
    uint64_t mant = f >> 21;                    // 0x80000000..0xFFFFFFFF
    int e = ex - 1022;
    if (f & 1ull << 20) { mant++; if (mant >> 32) { mant >>= 1; e++; } }
    if (e + 128 > 255) { flags |= COPRO_ST_OVF; e = 127; mant = 0xFFFFFFFFu; }
    if (e + 128 < 1) { for (int k = 0; k < 5; k++) res8(0); return; }
    uint32_t m32 = ((uint32_t)mant & 0x7FFFFFFFu) | (neg ? 0x80000000u : 0);
    res8((uint8_t)m32); res8((uint8_t)(m32 >> 8)); res8((uint8_t)(m32 >> 16)); res8((uint8_t)(m32 >> 24));
    res8((uint8_t)(e + 128));
}

static int64_t UB_HOT(clamp64)(int64_t v, int64_t lo, int64_t hi) {
    if (v < lo) { flags |= COPRO_ST_OVF; return lo; }
    if (v > hi) { flags |= COPRO_ST_OVF; return hi; }
    return v;
}

static uint64_t UB_HOT(mag64)(int64_t v) { return v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v; }

// an integer result; RAW: `bytes` long, signed or unsigned
static void out_int(int64_t v, int bytes, bool is_signed) {
    if (out_format == COPRO_FMT_INT) { res16((uint16_t)(int16_t)clamp64(v, -32768, 32767)); return; }
    if (out_format == COPRO_FMT_REAL) { res_real(v < 0, mag64(v), 0); return; }
    const int bits = bytes * 8;
    const int64_t lo = is_signed ? -((int64_t)1 << (bits - 1)) : 0;
    const int64_t hi = is_signed ? ((int64_t)1 << (bits - 1)) - 1 : (int64_t)(((uint64_t)1 << bits) - 1);
    v = clamp64(v, lo, hi);
    for (int i = 0; i < bytes; i++) res8((uint8_t)((uint64_t)v >> (8 * i)));
}

// a 16.16 fixed-point result (v = value * 65536, any size); RAW: 32 bits
static void UB_HOT(out_fix)(int64_t v) {
    if (out_format == COPRO_FMT_INT) {
        const int64_t r = v >= 0 ? (v + 0x8000) >> 16 : -(int64_t)((mag64(v) + 0x8000) >> 16);
        res16((uint16_t)(int16_t)clamp64(r, -32768, 32767));
        return;
    }
    if (out_format == COPRO_FMT_REAL) { res_real(v < 0, mag64(v), 16); return; }
    res32((uint32_t)(int32_t)clamp64(v, INT32_MIN, INT32_MAX));
}

// ---------------------------------------------------------------- math (from v7, in 64 bits)
#define FP_ONE   0x00010000
#define FP_HALF  0x00008000
static int64_t UB_HOT(fmul)(int64_t a, int64_t b) { return (a * b) / 65536; }   // 16.16 x 16.16, |a|,|b| < 2^31

static const int16_t sin_table[256] UB_HOTDATA = {
       0,    6,   12,   18,   25,   31,   37,   43,   49,   56,   62,   68,   74,   80,   86,   92,
      97,  103,  109,  115,  120,  126,  131,  136,  142,  147,  152,  157,  162,  167,  171,  176,
     181,  185,  189,  193,  197,  201,  205,  209,  212,  216,  219,  222,  225,  228,  231,  233,
     236,  238,  240,  242,  244,  246,  247,  249,  250,  251,  252,  252,  253,  254,  254,  254,
     255,  254,  254,  254,  253,  252,  252,  251,  250,  249,  247,  246,  244,  242,  240,  238,
     236,  233,  231,  228,  225,  222,  219,  216,  212,  209,  205,  201,  197,  193,  189,  185,
     181,  176,  171,  167,  162,  157,  152,  147,  142,  136,  131,  126,  120,  115,  109,  103,
      97,   92,   86,   80,   74,   68,   62,   56,   49,   43,   37,   31,   25,   18,   12,    6,
       0,   -6,  -12,  -18,  -25,  -31,  -37,  -43,  -49,  -56,  -62,  -68,  -74,  -80,  -86,  -92,
     -97, -103, -109, -115, -120, -126, -131, -136, -142, -147, -152, -157, -162, -167, -171, -176,
    -181, -185, -189, -193, -197, -201, -205, -209, -212, -216, -219, -222, -225, -228, -231, -233,
    -236, -238, -240, -242, -244, -246, -247, -249, -250, -251, -252, -252, -253, -254, -254, -254,
    -255, -254, -254, -254, -253, -252, -252, -251, -250, -249, -247, -246, -244, -242, -240, -238,
    -236, -233, -231, -228, -225, -222, -219, -216, -212, -209, -205, -201, -197, -193, -189, -185,
    -181, -176, -171, -167, -162, -157, -152, -147, -142, -136, -131, -126, -120, -115, -109, -103,
     -97,  -92,  -86,  -80,  -74,  -68,  -62,  -56,  -49,  -43,  -37,  -31,  -25,  -18,  -12,   -6,
};

static uint64_t UB_HOT(isqrt64)(uint64_t val) {
    uint64_t root = 0, bit = (uint64_t)1 << 62;
    while (bit > val) bit >>= 2;
    while (bit) {
        if (val >= root + bit) { val -= root + bit; root = (root >> 1) + bit; }
        else root >>= 1;
        bit >>= 2;
    }
    return root;
}

static uint8_t UB_HOT(iatan2)(int16_t y, int16_t x) {
    if (x == 0 && y == 0) return 0;
    float angle = atan2f((float)y, (float)x);
    if (angle < 0) angle += 2.0f * 3.14159265f;
    int a = (int)(angle * 256.0f / (2.0f * 3.14159265f) + 0.5f);
    return (uint8_t)(a & 0xFF);
}

static int64_t UB_HOT(fdiv)(int64_t a, int64_t b) {                      // 16.16 / 16.16
    if (b == 0) { flags |= COPRO_ST_DIV0; return a >= 0 ? INT32_MAX : INT32_MIN; }
    return (a * 65536) / b;
}

// |(x, y, z)| in 16.16: the squares are 32.32 (up to 3 * 2^62, fits 64 bits unsigned)
static int64_t vec_len(int64_t x, int64_t y, int64_t z) {
    const uint64_t sq = mag64(x) * mag64(x) + mag64(y) * mag64(y) + mag64(z) * mag64(z);
    return (int64_t)isqrt64(sq);
}

static void push_matrix(const int64_t m[4][4]) {
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) out_fix(m[r][c]);
}

static void rot_matrix(int axis, uint8_t angle) {
    const int64_t c = (int64_t)sin_table[(angle + 64) & 0xFF] * 256;  // -255..255 -> 16.16
    const int64_t s = (int64_t)sin_table[angle] * 256;
    int64_t m[4][4] = { { FP_ONE, 0, 0, 0 }, { 0, FP_ONE, 0, 0 }, { 0, 0, FP_ONE, 0 }, { 0, 0, 0, FP_ONE } };
    if (axis == 0) { m[1][1] = c; m[1][2] = -s; m[2][1] = s; m[2][2] = c; }
    if (axis == 1) { m[0][0] = c; m[0][2] = s; m[2][0] = -s; m[2][2] = c; }
    if (axis == 2) { m[0][0] = c; m[0][1] = -s; m[1][0] = s; m[1][1] = c; }
    push_matrix(m);
}

// ---------------------------------------------------------------- card memory
// Card memory a DMA is still writing (hal_dma_*: the Z-buffer clear), [dma_lo, dma_hi): anything
// that looks there first waits for it. Every card memory access outside VRAM starts at mem_ptr
// (the Z-buffer's and textures' base pointers too, a command at a time).
static uint32_t dma_lo, dma_hi;
// (inlined wherever it's used: a function given its own SRAM section is never inlined, and from
// flash each call would go through a long-jump stub)
#if defined(UB_DEVICE) && UB_DEVICE
static uint8_t *card_base;                      // the card memory, read once (on the card it never moves)
static uint32_t card_size;
#endif
// The Z-buffer cleared lazily (ZBUF_CLEAR, zv_*): while zv_hi_a, card memory [zv_lo_a, zv_hi_a) is
// a Z-buffer whose rows hold their values only where drawn since the clear (the rest 0xFFFF by
// definition); anything else that reaches into it (mem_ptr) has the rest filled in first (zv_flush)
static inline __attribute__((always_inline)) uint8_t *mem_ptr_nz(uint32_t addr) {   // (not settling it)
    addr &= 0xFFFFFF;
    if (dma_hi && addr >= dma_lo && addr < dma_hi) { hal_dma_wait(); dma_hi = 0; }
    if (addr < 0x80000) return v9990_vram_at(addr);   // the V9990's VRAM (physical order)
#if defined(UB_DEVICE) && UB_DEVICE
    if (!card_base) { card_base = hal_card_memory(); card_size = hal_card_memory_size(); }
    if (addr >= card_size) return 0;
    return card_base + addr;
#else
    if (addr >= hal_card_memory_size()) return 0;
    return hal_card_memory() + addr;
#endif
}
static inline __attribute__((always_inline)) uint8_t *mem_ptr(uint32_t addr) {
    const uint32_t a = addr & 0xFFFFFF;
    if (zv_hi_a && a >= zv_lo_a && a < zv_hi_a) zv_flush();
    return mem_ptr_nz(addr);
}
static uint32_t song_put;                       // bytes of a song put in (SONG_SPACE), from card memory &100000
static uint8_t mem_rd8(uint32_t a) { copro_work.mem++; uint8_t *p = mem_ptr(a); return p ? *p : 0xFF; }
static void texv_wrote(uint32_t a, uint32_t n);
static void mem_wr8(uint32_t a, uint8_t v) { copro_work.mem++; texv_wrote(a, 1); uint8_t *p = mem_ptr(a); if (p) *p = v; }
static uint16_t mem_rd16(uint32_t a) { return (uint16_t)(mem_rd8(a) | mem_rd8(a + 1) << 8); }
static void mem_wr16(uint32_t a, uint16_t v) { mem_wr8(a, (uint8_t)v); mem_wr8(a + 1, (uint8_t)(v >> 8)); }

// ---------------------------------------------------------------- the V9990 image
// The fast dots: in a bit-map mode with all of VRAM (v9990_bitmap), straight into VRAM, worked
// out once a command (fd_resolve). No V9990 lock: everything that draws there runs on core 0
// (the coprocessor, the V9990's own engine, the DVI lines); core 1's port writes touch other bytes
// or the registers. P1/P2 and a smaller VRAM go through the V9990 a dot at a time, locked.
// (fd_vram: 0, not a fast mode; else VRAM's PSRAM block. fd_fast: the first 64K of each half in SRAM, or 0.
// fd_bpp, fd_lb, fd_wm, fd_hm: bits a dot, bytes a line, width - 1, height - 1: in ub_hs, above)
// The one-dot shortcut: 8 bits a dot and the dot in the SRAM part of VRAM (fd_at's mapping, worked
// out: logical l = y x lb + x, its byte at fast + (x & 1) x 64K + y x lb/2 + x/2 when lb is even)
// (fd8: fd_fast when that holds, else 0; fd8_row: lb / 2. In ub_hs)
#if !(defined(UB_DEVICE) && UB_DEVICE)
#include <stdlib.h>
static int fd_off = -1;                         // the emulator: CPCSE_ULTRABOOST_SLOWDOTS=1, the old way
#endif
static inline bool fd_slow(void) {             // the old way everywhere (the A/B check)
#if !(defined(UB_DEVICE) && UB_DEVICE)
    return fd_off > 0;
#else
    return false;
#endif
}
// SURFACE: the picture everything draws into, in card memory (sf_mode 0: the V9990's)
static uint8_t sf_mode;
static uint32_t sf_at;
static __attribute__((noinline)) void fd_surface(void) {   // laid out as VRAM is, so all that follows is the same
    fd_vram = mem_ptr_nz(sf_at); fd_fast = 0; fd8 = 0;
    fd_bpp = (sf_mode & 1) ? 8 : 16;
    const int w = 256 << ((sf_mode - 1) >> 1);
    fd_lb = w * fd_bpp / 8; fd_wm = w - 1; fd_hm = 0x80000 / fd_lb - 1;
    fd8_row = (uint32_t)fd_lb >> 1;
}
static inline __attribute__((always_inline)) void fd_resolve(void) {
    int b = 8, w = 256, h = 2048;
    if (sf_mode) { fd_surface(); return; }
#if !(defined(UB_DEVICE) && UB_DEVICE)
    if (fd_off < 0) { const char *e = getenv("CPCSE_ULTRABOOST_SLOWDOTS"); fd_off = e && *e && *e != '0'; }
    if (fd_off) { fd_vram = 0; return; }
#endif
    fd_vram = v9990_bitmap(&b, &w, &h);
    if (fd_vram) { uint8_t *slow; v9990_vram_regions(&fd_fast, &slow); }
    fd_bpp = b; fd_lb = w * b / 8; fd_wm = w - 1; fd_hm = h - 1;
    fd8 = (fd_vram && fd_fast && b == 8 && !(fd_lb & 1)) ? fd_fast : 0;
    fd8_row = (uint32_t)fd_lb >> 1;
}
// logical byte l's place: physical (l & 1) << 18 | l >> 1, in SRAM for the first 64K of each half
static inline uint8_t *fd_at(uint32_t l) {
    l &= 0x7FFFF;
    const uint32_t ph = (l & 1) << 18 | l >> 1;
    if (fd_fast && (ph & 0x3FFFF) < 0x10000) return fd_fast + ((ph >> 2 & 0x10000) | (ph & 0xFFFF));
    return fd_vram + ph;
}
static inline void fd_put(int x, int y, unsigned c) {
    x &= fd_wm; y &= fd_hm;
    const uint32_t l = (uint32_t)y * (uint32_t)fd_lb + ((uint32_t)x * (uint32_t)fd_bpp >> 3);
    uint8_t *p = fd_at(l);
    switch (fd_bpp) {
    case 8: *p = (uint8_t)c; break;
    case 16: *p = (uint8_t)c; *fd_at(l + 1) = (uint8_t)(c >> 8); break;
    case 4: { const int sh = (x & 1) ? 0 : 4; *p = (uint8_t)((*p & ~(15 << sh)) | ((c << sh) & (15u << sh))); break; }
    default: { const int sh = 6 - 2 * (x & 3); *p = (uint8_t)((*p & ~(3 << sh)) | ((c << sh) & (3u << sh))); break; }
    }
}
static inline unsigned fd_get(int x, int y) {
    x &= fd_wm; y &= fd_hm;
    const uint32_t l = (uint32_t)y * (uint32_t)fd_lb + ((uint32_t)x * (uint32_t)fd_bpp >> 3);
    const uint8_t *p = fd_at(l);
    switch (fd_bpp) {
    case 8: return *p;
    case 16: return (unsigned)(*p | *fd_at(l + 1) << 8);
    case 4: return (x & 1) ? *p & 15u : (unsigned)*p >> 4;
    default: return (unsigned)*p >> (6 - 2 * (x & 3)) & 3u;
    }
}
// dots x0..x1 (both in the image) of image line y, one colour. 8 bits a dot: the even dots are
// one run in VRAM0 and the odd ones one in VRAM1
// a run of n bytes of v: words where it can (not the library's memset: that is in flash)
static void UB_NOLIB UB_HOT(fill_run)(uint8_t *d, uint8_t v, size_t n) {
    while (n && ((uintptr_t)d & 3)) { *d++ = v; n--; }
    const uint32_t w = v * 0x01010101u;
    uint32_t *q = (uint32_t *)d;
    for (; n >= 4; n -= 4) *q++ = w;
    d = (uint8_t *)q;
    while (n--) *d++ = v;
}
// BD16 (16 bits a dot, G5 R5 B5): a dot's low byte is in VRAM0 and its high byte in VRAM1, so a run is
// one run in each. c8_on: the colours the commands give are BD8 numbers, turned to BD16 here (and back, read): a
// program made for 256 colours keeps its numbers. By W_OPTIONS b1 (c8_opt), or because |GFX's mode was changed to
// BD16 by the card's setting 8 (c8_set; hc_mode at DRAW_RESET)
static bool c8_on, c8_opt, c8_set;
static inline unsigned c8_16(unsigned c) {
    const unsigned g = c >> 5 & 7, r = c >> 2 & 7, b = c & 3;
    return (g << 2 | g >> 1) << 10 | (r << 2 | r >> 1) << 5 | (b << 3 | b << 1 | b >> 1);
}
static inline unsigned c16_8(unsigned c) { return (c >> 12 & 7) << 5 | (c >> 7 & 7) << 2 | (c >> 3 & 3); }    // (c8_16's own back exactly)
// W_COLOURS: a program's own 256 colours for those numbers (0: the BD8 ones), in card memory: 2 bytes each, then
// spread out as e16_c8 is (4 each)
#define C8_MEM 0x62F000u
static const uint16_t *c8_pal;
static __attribute__((noinline)) unsigned c8_col(unsigned c) { return c8_pal ? c8_pal[c & 255] : c8_16(c); }   // (from flash: SRAM has no room to have it in each place)
static void UB_HOT(put_strided)(uint8_t *dst, const uint8_t *src, int step, int n);
static __attribute__((noinline)) void fd_span16(int y, int x0, int x1, unsigned c) {
    const uint32_t l = (uint32_t)(y & fd_hm) * (uint32_t)fd_lb + (uint32_t)x0 * 2u;
    fill_run(fd_at(l), (uint8_t)c, (size_t)(x1 - x0 + 1));
    fill_run(fd_at(l + 1), (uint8_t)(c >> 8), (size_t)(x1 - x0 + 1));
}
static void fd_run16(int y, int x0, int x1, const uint16_t *col) {
    if (x0 > x1) return;
    copro_work.dots += (uint32_t)(x1 - x0 + 1);
    copro_work.spans++;
    const uint32_t l = (uint32_t)(y & fd_hm) * (uint32_t)fd_lb + (uint32_t)x0 * 2u;
    put_strided(fd_at(l), (const uint8_t *)col, 2, x1 - x0 + 1);
    put_strided(fd_at(l + 1), (const uint8_t *)col + 1, 2, x1 - x0 + 1);
}
static __attribute__((noinline)) void fd_run8_16(int y, int x0, int x1, const uint8_t *col) {   // BD8 numbers
    uint16_t t[64];
    const uint32_t runs = copro_work.spans;
    for (int x = x0; x <= x1; x += 64) {
        const int n = x1 - x + 1 < 64 ? x1 - x + 1 : 64;
        for (int i = 0; i < n; i++) { const uint8_t c = col[x - x0 + i]; t[i] = c8_pal ? c8_pal[c] : (uint16_t)c8_16(c); }
        fd_run16(y, x, x + n - 1, t);
    }
    copro_work.spans = runs + 1;
}
static void UB_NOLIB UB_HOT(fd_span)(int y, int x0, int x1, unsigned c) {
    if (x0 > x1) return;
    copro_work.dots += (uint32_t)(x1 - x0 + 1);
    copro_work.spans++;
    if (fd_bpp == 16) { fd_span16(y, x0, x1, c8_on ? c8_col(c) : c); return; }
    if (fd_bpp != 8) { for (int x = x0; x <= x1; x++) fd_put(x, y, c); return; }
    if (fd8 && x1 - x0 < 24) {                  // short, in SRAM (fd8): a byte at a time
        const uint32_t yy = (uint32_t)(y & fd_hm) * fd8_row;
        if (yy + ((unsigned)x1 >> 1) < 0x10000u) {
            for (int x = x0; x <= x1; x++) fd8[((unsigned)(x & 1) << 16) | (yy + ((unsigned)x >> 1))] = (uint8_t)c;
            return;
        }
    }
    const uint32_t row = (uint32_t)(y & fd_hm) * (uint32_t)fd_lb;
    const int xe = x0 + (x0 & 1), xo = x0 + !(x0 & 1);
    if (xe <= x1) fill_run(fd_at(row + (uint32_t)xe), (uint8_t)c, (size_t)((x1 - xe) / 2 + 1));
    if (xo <= x1) fill_run(fd_at(row + (uint32_t)xo), (uint8_t)c, (size_t)((x1 - xo) / 2 + 1));
}
// n bytes from src (every step-th) to dst, as 32-bit words where dst lines up (uncached PSRAM: a
// transfer a word rather than a byte)
static void UB_NOLIB UB_HOT(put_strided)(uint8_t *dst, const uint8_t *src, int step, int n) {
    while (n > 0 && ((uintptr_t)dst & 3)) { *dst++ = *src; src += step; n--; }
    volatile uint32_t *w = (volatile uint32_t *)dst;
    for (; n >= 4; n -= 4, src += 4 * step)
        *w++ = (uint32_t)src[0] | (uint32_t)src[step] << 8 | (uint32_t)src[2 * step] << 16 | (uint32_t)src[3 * step] << 24;
    dst = (uint8_t *)w;
    while (n-- > 0) { *dst++ = *src; src += step; }
}
// dots x0..x1 of image line y from col[0..] (8 bits a dot): the even dots one run in VRAM0, the
// odd ones one in VRAM1
static void UB_HOT(fd_run8)(int y, int x0, int x1, const uint8_t *col) {
    if (x0 > x1) return;
    if (!fd_vram) {                             // (no bitmap to write straight into: a dot at a time)
        for (int x = x0; x <= x1; x++) v9990_put_dot(x, y, col[x - x0]);
        copro_work.dots += (uint32_t)(x1 - x0 + 1);
        return;
    }
    if (fd_bpp == 16) { fd_run8_16(y, x0, x1, col); return; }
    copro_work.dots += (uint32_t)(x1 - x0 + 1);
    copro_work.spans++;
    if (fd8 && x1 - x0 < 24) {                  // short, in SRAM (fd8): a byte at a time
        const uint32_t yy = (uint32_t)(y & fd_hm) * fd8_row;
        if (yy + ((unsigned)x1 >> 1) < 0x10000u) {
            for (int x = x0; x <= x1; x++) fd8[((unsigned)(x & 1) << 16) | (yy + ((unsigned)x >> 1))] = col[x - x0];
            return;
        }
    }
    const uint32_t row = (uint32_t)(y & fd_hm) * (uint32_t)fd_lb;
    const int xe = x0 + (x0 & 1), xo = x0 + !(x0 & 1);
    if (xe <= x1) put_strided(fd_at(row + (uint32_t)xe), col + (xe - x0), 2, (x1 - xe) / 2 + 1);
    if (xo <= x1) put_strided(fd_at(row + (uint32_t)xo), col + (xo - x0), 2, (x1 - xo) / 2 + 1);
}
static inline void wput_raw(int x, int y, unsigned c) {     // (raw: the mode's own dot value)
    copro_work.dots++;
    if (fd_vram) fd_put(x, y, c); else v9990_put_dot(x, y, c);
}
static inline unsigned wget_raw(int x, int y) { copro_work.reads++; return fd_vram ? fd_get(x, y) : v9990_get_dot(x, y); }
static inline void wput(int x, int y, unsigned c) { wput_raw(x, y, c8_on && fd_bpp == 16 ? c8_col(c) : c); }
static inline unsigned wget(int x, int y) { const unsigned c = wget_raw(x, y); return c8_on && fd_bpp == 16 ? c16_8(c) : c; }
// (vpx0 vpy0 vpw vph: the viewport, resolved for this command. In ub_hs)
// the viewport and the image, as one rectangle (resolve_viewport): x - clip_x < clip_w, ...
// (clip_x clip_y clip_w clip_h, imgw imgh: in ub_hs)

static uint8_t *zb_base, *tx_base;               // the Z-buffer, the v7 texture: one block each, or 0

// The v7 texture (tex_addr, TEX_SIZE) copied to SRAM, up to 16K (128 x 64 texels), as the slot
// textures are (texs_fast): its texels read at random would each be a PSRAM transfer. Copied the
// first time a span reads it, kept while the texture's address and size stay the same; dropped
// when its card memory is written (MEM_WRITE, ZBUF_CLEAR, any mem_wr8). Not copied: a texture in
// VRAM, or one the copro's own areas (fonts to texture slots), or the Z-buffer, reach into.
#define TEXV_MAX 16384u
static UB_3D_DATA uint8_t texv[TEXV_MAX] __attribute__((aligned(4)));   // (shared with texs_fast's copy: texc)
static void texc_forget(void);
static void scope_off(void);                    // (copro_scope.inc: the scope has this memory while it is on)
static uint32_t texv_lo, texv_hi;               // the card memory copied, [lo, hi); hi 0: none
static bool tx_pending;                         // this command: copy it at the first span
// The part of the Z-buffer written since its last clear, in Z-buffer dots (from the viewport's
// corner), as Z-tested drawing wrote it: ZBUF_CLEAR clears just that. zr_all: all of it (the first
// clear, a new address or viewport, or card memory written over it any other way).
static bool zr_all = true;
static uint32_t zr_addr, zr_w, zr_h;
static int zr_x0, zr_y0, zr_x1 = -1, zr_y1 = -1;
static inline void zr_mark(int c0, int c1, int r) {
    if (c0 < zr_x0) zr_x0 = c0;
    if (c1 > zr_x1) zr_x1 = c1;
    if (r < zr_y0) zr_y0 = r;
    if (r > zr_y1) zr_y1 = r;
}
// The lazy clear: row r (of the viewport) holds its Z values in dots zv_l[r]..zv_r[r] (from the
// viewport's left), written since the clear; the rest are 0xFFFF without being written. ZBUF_CLEAR
// just empties the rows; Z-tested drawing reads only the written part (zc_load) and widens it as
// it writes, filling any gap it leaves with 0xFFFF (zv_extend), so each row's part stays one run.
#define ZV_ROWS 512
static UB_3D_DATA int16_t zv_l[ZV_ROWS], zv_r[ZV_ROWS];
static void UB_NOLIB UB_HOT(fill_run)(uint8_t *d, uint8_t v, size_t n);
// dots a..b of row r about to be written, every one: the row's part widened to take them in
static void UB_3D(zv_extend)(int r, int a, int b) {
    const int l = zv_l[r], h = zv_r[r];
    if (h < l) { zv_l[r] = (int16_t)a; zv_r[r] = (int16_t)b; return; }
    uint8_t *const row = zv_base + (uint32_t)r * (uint32_t)zv_w * 2u;
    if (b < l - 1) { fill_run(row + 2 * (b + 1), 0xFF, (size_t)(2 * (l - b - 1))); copro_work.mem += (uint32_t)(2 * (l - b - 1)); }
    if (a > h + 1) { fill_run(row + 2 * (h + 1), 0xFF, (size_t)(2 * (a - h - 1))); copro_work.mem += (uint32_t)(2 * (a - h - 1)); }
    if (a < l) zv_l[r] = (int16_t)a;
    if (b > h) zv_r[r] = (int16_t)b;
}
// the whole Z-buffer as it reads: every dot not written since the clear made 0xFFFF; lazy no more
static void zv_flush(void) {
    if (!zv_on) return;
    place_3d();
    zs_wait();
    zv_on = false; zv_hi_a = 0;
    for (int r = 0; r < zv_h; r++) {
        uint8_t *const row = zv_base + (uint32_t)r * (uint32_t)zv_w * 2u;
        const int l = zv_l[r], h = zv_r[r];
        if (h < l) { fill_run(row, 0xFF, (size_t)zv_w * 2u); continue; }
        if (l > 0) fill_run(row, 0xFF, (size_t)(2 * l));
        if (h < zv_w - 1) fill_run(row + 2 * (h + 1), 0xFF, (size_t)(2 * (zv_w - 1 - h)));
    }
    zr_all = true;
}
static void texv_wrote(uint32_t a, uint32_t n) {
    a &= 0xFFFFFF;
    if (texv_hi && a < texv_hi && a + n > texv_lo) texv_hi = 0;
    if (a < zr_addr + zr_w * zr_h * 2u && a + n > zr_addr) zr_all = true;
}
static void texv_fill(void) {                   // tx_base (PSRAM) -> texv
    tx_pending = false;
    scope_off();
    texc_forget();                              // (the slot texture's copy shared this buffer)
    const uint32_t n = 2u << tex_w_log2 << tex_h_log2;
    if (((uintptr_t)tx_base & 3) == 0) { hal_dma_copy32(texv, tx_base, n / 4); hal_dma_wait(); }
    else memcpy(texv, tx_base, n);
    for (uint32_t i = n & ~3u; i < n; i++) texv[i] = tx_base[i];
    copro_work.mem += n;
    texv_lo = tex_addr & 0xFFFFFF; texv_hi = texv_lo + n;
    tx_base = texv;
}
// (every command starts here: in SRAM, with what it calls, so no command's start can miss the
// flash cache however the code in flash happens to be laid out)
static void resolve_viewport(void) {
    fd_resolve();
    if (sf_mode) { imgw = fd_wm + 1; imgh = 256; }
    else { imgw = v9990_image_width(); imgh = v9990_image_height(); }
    if (vp_w > 0 && vp_h > 0) { vpx0 = vp_x; vpy0 = vp_y; vpw = vp_w; vph = vp_h; }
    else { vpx0 = 0; vpy0 = 0; vpw = imgw; vph = imgh; }
    const uint32_t zn = (uint32_t)(vpw > 0 ? vpw : 0) * (uint32_t)(vph > 0 ? vph : 0) * 2u;
    zb_base = zn ? mem_ptr_nz(zbuf_addr) : 0;
    if (zb_base && mem_ptr_nz(zbuf_addr + zn - 1) != zb_base + zn - 1) zb_base = 0;   // not one block
    if (zv_on && (zb_base != zv_base || vpw != zv_w || vph != zv_h)) zv_flush();   // another Z-buffer now
    const uint32_t tn = (2u << tex_w_log2 << tex_h_log2);
    tx_base = mem_ptr(tex_addr);
    if (tx_base && mem_ptr(tex_addr + tn - 1) != tx_base + tn - 1) tx_base = 0;
    if (fd_slow()) zb_base = tx_base = 0;
    if ((zbuf_addr & 0xFFFFFF) != zr_addr || (uint32_t)vpw != zr_w || (uint32_t)vph != zr_h) zr_all = true;
    {
        const int x0 = vpx0 > 0 ? vpx0 : 0, y0 = vpy0 > 0 ? vpy0 : 0;
        const int x1 = vpx0 + vpw < imgw ? vpx0 + vpw : imgw, y1 = vpy0 + vph < imgh ? vpy0 + vph : imgh;
        clip_x = x0; clip_y = y0;
        clip_w = x1 > x0 ? (unsigned)(x1 - x0) : 0; clip_h = y1 > y0 ? (unsigned)(y1 - y0) : 0;
    }
    tx_pending = false;
    if (tx_base && tn <= TEXV_MAX) {
        const uint32_t lo = tex_addr & 0xFFFFFF, hi = lo + tn;
        if (texv_hi && texv_lo == lo && texv_hi == hi) tx_base = texv;        // already copied
        else tx_pending = lo >= 0x80000u                                     // not VRAM
            && !(lo < 0x560000u && hi > 0x380000u)                           // not the copro's own areas
            && !(zb_base && lo < (zbuf_addr & 0xFFFFFF) + zn && hi > (zbuf_addr & 0xFFFFFF));   // not the Z-buffer
    }
}

static inline bool in_view(int x, int y) {
    return (unsigned)(x - clip_x) < clip_w && (unsigned)(y - clip_y) < clip_h;
}

// The V9990 double buffer (GFX_DBUF): page p is image lines 256p..256p+255. pg_cur >= 0:
// moving objects and models, into that page only; else every drawing goes into both pages
// (double buffered) or page 0.
#define PAGE_LINES 256
// (pg_double; pg_draw: the hidden page, drawn into; pg_cur. In ub_hs)
static uint8_t ov_taken;                        // OVERLAY_NEW: slots given out (a bit each)
static void overlay_off(int i) { v9990_overlay(i, -1, 0, 0, 0, 0, false, 0, 0, 0, 0, false, false); }
static void overlays_off(void) { for (int i = 0; i < V9990_OVERLAYS; i++) overlay_off(i); v9990_overlay_front(-1); }
// The drawings' memory: columns of 128K (and 128K more, 256K after it), by the first one's 64K. The first three are what
// OVERLAY_NEW always gave slots 0-2. 0-1, 4-5 and 7-6 are side by side: 256K, a drawing of 1024 dots at 16 bits. The last
// used first holds textures (TEX_PTR's own &300000), so it is given last
static const uint8_t ov_col[8] = { 0x08, 0x0A, 0x12, 0x20, 0x18, 0x1A, 0x32, 0x30 };
static uint8_t ov_own[8];                       // whose: a slot + 1
static uint8_t ov_who[8];                       // OVERLAY_OWNERS: the program each slot was given to
static void scope_leave(uint32_t col);
static void ov_free(int slot) {
    for (int c = 0; c < 8; c++) if (ov_own[c] == slot + 1) scope_leave(ov_col[c]);
    ov_taken &= (uint8_t)~(1u << slot);
    for (int c = 0; c < 8; c++) if (ov_own[c] == slot + 1) ov_own[c] = 0;
    overlay_off(slot);
}
// a slot below `slots` (3 is the desktop's), and room for n drawings of SURFACE's mode: their addresses in at -> it, or 255
static int ov_open(int slots, int mode, int n, uint32_t at[2]) {
    int slot = 0;
    while (slot < slots && (slot == 3 || (ov_taken >> slot & 1))) slot++;
    at[0] = at[1] = 0;
    if (slot >= slots || mode < 1 || mode > 6 || n < 1 || n > 2) return 255;
    const uint32_t size = 0x8000u << (((mode - 1) >> 1) + !(mode & 1));     // a drawing's bytes in each half
    for (int i = 0; i < n; i++) {
        int c = 0;
        if (i && size * 2 <= 0x20000u) { at[1] = at[0] + size; break; }     // (in the same column)
        if (size > 0x20000u) {
            static const uint8_t pair[3][2] = { { 4, 5 }, { 0, 1 }, { 7, 6 } };
            while (c < 3 && (ov_own[pair[c][0]] | ov_own[pair[c][1]])) c++;
            if (c == 3) { ov_free(slot); at[0] = at[1] = 0; return 255; }
            ov_own[pair[c][1]] = (uint8_t)(slot + 1); c = pair[c][0];
        } else {
            if (slot < 3 && !i && !ov_own[slot]) c = slot;
            while (c < 8 && ov_own[c]) c++;
            if (c == 8) { ov_free(slot); at[0] = at[1] = 0; return 255; }
        }
        ov_own[c] = (uint8_t)(slot + 1);
        at[i] = (uint32_t)ov_col[c] << 16;
        if (n == 1) at[1] = at[0];
    }
    ov_taken |= (uint8_t)(1u << slot);
    ov_who[slot] = bus_get_read(PORT(COPRO_P_LOCK)) & 127;
    v9990_overlay_front(slot);
    return slot;
}
static bool flip_wait;                          // GFX_FLIP: waiting for the picture to show it
static uint32_t flip_frame, flip_field;   // the display frame and the chip field the flip came in

// GFX_SCROLL_XY: layer A (in B1 the picture) and layer B (P1), queued as one set of R#17-24
// so they change between pictures. B1 rolls within the 256-line page (R#18 R256).
static int scr_ax, scr_ay, scr_bx, scr_by;
static bool p1_now(void) { return (v9990_get_reg(6) >> 6) == 0; }
static void apply_scroll(int page) {            // inside v9990_lock
    if (sf_mode) return;
    int r[8];
    if (p1_now()) {
        r[0] = scr_ay & 255; r[1] = (scr_ay >> 8) & 1; r[2] = scr_ax & 7; r[3] = (scr_ax >> 3) & 63;
        r[4] = scr_by & 255; r[5] = (scr_by >> 8) & 1; r[6] = scr_bx & 7; r[7] = (scr_bx >> 3) & 63;
    } else {
        r[0] = scr_ay & 255; r[1] = 0x40 | (page & 1); r[2] = scr_ax & 7; r[3] = (scr_ax >> 3) & 31;
        for (int i = 4; i < 8; i++) r[i] = v9990_get_reg(21 + i - 4);
    }
    v9990_queue_scroll(r);
}

static void UB_HOT(pix)(int x, int y, unsigned colour) {
    if (!in_view(x, y)) return;
    copro_work.pdots++;                         // a dot on its own
    if (fd8) {                                  // the shortcut (fd8): the same byte fd_put writes
        const uint32_t yy = (uint32_t)(pg_cur >= 0 ? y + PAGE_LINES * pg_cur : y);
        const uint32_t o = yy * fd8_row + ((unsigned)x >> 1);
        const uint32_t o2 = o + PAGE_LINES * fd8_row;
        const bool twice = pg_cur < 0 && pg_double;
        if (o < 0x10000u && (!twice || o2 < 0x10000u)) {
            uint8_t *b = fd8 + ((unsigned)(x & 1) << 16);
            b[o] = (uint8_t)colour; copro_work.dots++;
            if (twice) { b[o2] = (uint8_t)colour; copro_work.dots++; }
            return;
        }
    }
    if (!fd_vram) v9990_lock();
    if (pg_cur >= 0) wput(x, y + PAGE_LINES * pg_cur, colour);
    else {
        wput(x, y, colour);
        if (pg_double) wput(x, y + PAGE_LINES, colour);
    }
    if (!fd_vram) v9990_unlock();
}

static unsigned UB_HOT(get_pix)(int x, int y) {
    if (x < 0 || y < 0 || x >= imgw || y >= imgh) return 0;
    const int page = pg_cur >= 0 ? pg_cur : pg_double ? pg_draw : 0;
    if (fd8) {                                  // the shortcut (fd8)
        const uint32_t o = (uint32_t)(y + PAGE_LINES * page) * fd8_row + ((unsigned)x >> 1);
        if (o < 0x10000u) { copro_work.reads++; return fd8[((unsigned)(x & 1) << 16) | o]; }
    }
    if (fd_vram) return wget(x, y + PAGE_LINES * page);
    v9990_lock();
    unsigned v = wget(x, y + PAGE_LINES * page);
    v9990_unlock();
    return v;
}

// Z-tested dot: the Z-buffer is 16 bits a dot over the viewport, lower = nearer
static void UB_3D(pix_z)(int x, int y, uint16_t z, unsigned colour) {
    if (!in_view(x, y)) return;
    zs_wait();
    const uint32_t zo = ((uint32_t)(y - vpy0) * (uint32_t)vpw + (uint32_t)(x - vpx0)) * 2u;
    uint8_t *zp, *zq;
    if (zb_base) { zp = zb_base + zo; zq = zp + 1; }
    else { zp = mem_ptr(zbuf_addr + zo); zq = mem_ptr(zbuf_addr + zo + 1); if (!zp || !zq) return; }
    if (zv_on) {                                // (zb_base) not written since the clear: 0xFFFF
        const int r = y - vpy0, c = x - vpx0;
        if (c < zv_l[r] || c > zv_r[r]) {
            if (z == 0xFFFF) return;
            zv_extend(r, c, c);
            *zp = (uint8_t)z; *zq = (uint8_t)(z >> 8); copro_work.mem += 2;
            zr_mark(c, c, r); pix(x, y, colour);
            return;
        }
    }
    copro_work.mem += 2;
    if (zq == zp + 1 && !((uintptr_t)zp & 1)) {  // one 16-bit transfer each way
        volatile uint16_t *zw = (volatile uint16_t *)zp;
        if (z < *zw) { copro_work.mem += 2; *zw = z; zr_mark(x - vpx0, x - vpx0, y - vpy0); pix(x, y, colour); }
        return;
    }
    if (z < (uint16_t)(*zp | *zq << 8)) {
        copro_work.mem += 2; *zp = (uint8_t)z; *zq = (uint8_t)(z >> 8);
        zr_mark(x - vpx0, x - vpx0, y - vpy0); pix(x, y, colour);
    }
}

static inline uint16_t texel(uint8_t u, uint8_t v) {
    copro_work.texels++;
    const unsigned tw = 1u << tex_w_log2, th = 1u << tex_h_log2;
    const uint32_t o = ((uint32_t)(v & (th - 1)) * tw + (u & (tw - 1))) * 2u;
    if (tx_base) { if (tx_base != texv) copro_work.mem += 2; return (uint16_t)(tx_base[o] | tx_base[o + 1] << 8); }
    return mem_rd16(tex_addr + o);
}

static void UB_HOT(span_flat)(int y, int xs, int xe, unsigned colour) {      // [xs, xe)
    if (xs > xe) { int t = xs; xs = xe; xe = t; }
    if (fd_vram) {                              // the fast way: clipped once, then a run
        if (y < vpy0 || y >= vpy0 + vph || y < 0 || y >= imgh) return;
        int lo = xs > vpx0 ? xs : vpx0, hi = xe - 1 < vpx0 + vpw - 1 ? xe - 1 : vpx0 + vpw - 1;
        if (lo < 0) lo = 0;
        if (hi >= imgw) hi = imgw - 1;
        if (lo > hi) return;
        if (pg_cur >= 0) fd_span(y + PAGE_LINES * pg_cur, lo, hi, colour);
        else { fd_span(y, lo, hi, colour); if (pg_double) fd_span(y + PAGE_LINES, lo, hi, colour); }
        return;
    }
    for (int x = xs; x < xe; x++) pix(x, y, colour);
}

// One span's Z values in SRAM: read from the Z-buffer (PSRAM) once, as words, tested here (as
// pix_z tests them, dot by dot, the same order), and the part that changed written back as words.
// A Z value read from PSRAM on its own is a transfer of its own (about 190 ns).
static UB_3D_DATA uint16_t zc_buf[1024];
static uint16_t *zc = zc_buf;                   // the span's: a half of zc_buf (up to 512 dots), else all of it
// The lazy clear's spans: the changed Z values go to the Z-buffer by DMA while the next span is
// worked out (from the half of zc_buf the next span does not use). In flight: zs_lo..zs_hi of
// the Z-buffer (0: none), from zs_src..zs_send. Anything else reading or writing those Z values
// waits for it (zs_wait).
static uint8_t *zs_lo, *zs_hi;
static const uint16_t *zs_src, *zs_send;
static inline void zs_wait(void) { if (zs_hi) { hal_dma_wait(); zs_hi = 0; zs_src = zs_send = 0; } }
static int zc_lo, zc_n, zc_d0, zc_d1;           // the span's dots in view: zc_lo.. (zc_n); changed zc_d0..zc_d1
static int zc_row;                              // its row in the Z-buffer
static uint8_t *zc_at;                          // zc[0]'s place in the Z-buffer
static void UB_NOLIB UB_HOT(get_run)(uint8_t *dst, const uint8_t *src, int n) {   // PSRAM -> SRAM, words where it can
    while (n > 0 && ((uintptr_t)src & 3)) { *dst++ = *src++; n--; }
    const volatile uint32_t *w = (const volatile uint32_t *)src;
    for (; n >= 4; n -= 4, dst += 4) { const uint32_t v = *w++; dst[0] = (uint8_t)v; dst[1] = (uint8_t)(v >> 8); dst[2] = (uint8_t)(v >> 16); dst[3] = (uint8_t)(v >> 24); }
    src = (const uint8_t *)w;
    while (n-- > 0) *dst++ = *src++;
}
static bool UB_NOLIB UB_3D(zc_load)(int y, int xs, int xe) {   // the span [xs, xe) of line y; false: dot by dot
    if (!zb_base || y < vpy0 || y >= vpy0 + vph || y < 0 || y >= imgh) return false;
    int lo = xs > vpx0 ? xs : vpx0, hi = xe - 1 < vpx0 + vpw - 1 ? xe - 1 : vpx0 + vpw - 1;
    if (lo < 0) lo = 0;
    if (hi >= imgw) hi = imgw - 1;
    if (lo > hi) { zc_n = 0; zc_lo = 0; zc_d0 = 1; zc_d1 = 0; return true; }   // none in view: none drawn
    if (hi - lo + 1 > 1024) return false;
    zc_lo = lo; zc_n = hi - lo + 1; zc_row = y - vpy0;
    zc_at = zb_base + ((uint32_t)(y - vpy0) * (uint32_t)vpw + (uint32_t)(lo - vpx0)) * 2u;
    if (zs_hi && zc_at < zs_hi && zc_at + 2 * zc_n > zs_lo) zs_wait();   // (the last span's, still being written)
    if (zc_n <= 512) zc = zc == zc_buf ? zc_buf + 512 : zc_buf;          // the other half
    else zc = zc_buf;
    if (zs_hi && zc < zs_send && zc + zc_n > zs_src) zs_wait();         // (that half still being sent)
    if (zv_on) {                                // just the part written since the clear
        const int c0 = lo - vpx0, l = zv_l[zc_row], h = zv_r[zc_row];
        const int a = c0 > l ? c0 : l, b = c0 + zc_n - 1 < h ? c0 + zc_n - 1 : h;
        if (a > b) { for (int i = 0; i < zc_n; i++) zc[i] = 0xFFFF; }
        else {
            for (int i = 0; i < a - c0; i++) zc[i] = 0xFFFF;
            get_run((uint8_t *)(zc + (a - c0)), zc_at + 2 * (a - c0), 2 * (b - a + 1));
            for (int i = b - c0 + 1; i < zc_n; i++) zc[i] = 0xFFFF;
            copro_work.mem += (uint32_t)(b - a + 1) * 2u;
        }
    } else {
        get_run((uint8_t *)zc, zc_at, zc_n * 2);
        copro_work.mem += (uint32_t)zc_n * 2u;
    }
    zc_d0 = zc_n; zc_d1 = -1;
    return true;
}
static inline bool zc_test(int x, uint16_t z) {
    const int i = x - zc_lo;
    if (i < 0 || i >= zc_n || z >= zc[i]) return false;
    zc[i] = z;
    if (i < zc_d0) zc_d0 = i;
    if (i > zc_d1) zc_d1 = i;
    return true;
}
static void UB_3D(zc_store)(void) {
    if (zc_d1 < zc_d0) return;
    const int n = zc_d1 - zc_d0 + 1;
    if (zv_on) {                                // by DMA, while the next span is worked out
        zv_extend(zc_row, zc_lo - vpx0 + zc_d0, zc_lo - vpx0 + zc_d1);
        uint8_t *const d = zc_at + 2 * zc_d0;
        hal_dma_copy16(d, zc + zc_d0, (uint32_t)n);   // (waits for the last first)
        zs_lo = d; zs_hi = d + 2 * n; zs_src = zc + zc_d0; zs_send = zc + zc_d0 + n;
    } else {
        put_strided(zc_at + 2 * zc_d0, (const uint8_t *)zc + 2 * zc_d0, 1, 2 * n);
        zr_mark(zc_lo - vpx0 + zc_d0, zc_lo - vpx0 + zc_d1, zc_row);
    }
    copro_work.mem += 2u * (uint32_t)n;
}

static void UB_HOT(span_flat_z)(int y, int xs, int xe, uint16_t z0, uint16_t z1, unsigned colour) {
    if (xs > xe) { int t = xs; xs = xe; xe = t; uint16_t tz = z0; z0 = z1; z1 = tz; }
    const int span = xe - xs;
    if (span <= 0) return;
    const int dz = (int)z1 - (int)z0;
    if (!fd_slow() && zc_load(y, xs, xe)) {
        // t = ((x - xs) << 8) / span, stepped (quotient q, remainder r): the same values, no
        // divide a dot. The dots that pass: runs (8 bits a dot, VRAM), else pix() each
        const bool runs = fd_vram && fd_bpp == 8;
        const int ya = pg_cur >= 0 ? y + PAGE_LINES * pg_cur : y, yb = pg_cur < 0 && pg_double ? y + PAGE_LINES : -1;
        const int qs = 256 / span, rstep = 256 % span;
        int q = 0, r = 0, rs = -1;
        for (int x = xs; x < xe; x++) {
            if (zc_test(x, (uint16_t)(z0 + ((dz * q) >> 8)))) { if (!runs) pix(x, y, colour); else if (rs < 0) rs = x; }
            else if (rs >= 0) { fd_span(ya, rs, x - 1, colour); if (yb >= 0) fd_span(yb, rs, x - 1, colour); rs = -1; }
            q += qs; r += rstep;
            if (r >= span) { q++; r -= span; }
        }
        if (rs >= 0) { fd_span(ya, rs, xe - 1, colour); if (yb >= 0) fd_span(yb, rs, xe - 1, colour); }
        zc_store();
        return;
    }
    for (int x = xs; x < xe; x++) {
        const int t = ((x - xs) << 8) / span;
        pix_z(x, y, (uint16_t)(z0 + ((dz * t) >> 8)), colour);
    }
}

static uint8_t span_run[1024];                  // a span built in SRAM (span_tex, tri_persp: one at a time)
static void tex_run_out(int y, int x0, int x1, const uint8_t *col) {   // as pix() would put them
    if (pg_cur >= 0) fd_run8(y + PAGE_LINES * pg_cur, x0, x1, col);
    else { fd_run8(y, x0, x1, col); if (pg_double) fd_run8(y + PAGE_LINES, x0, x1, col); }
}
static void UB_3D(span_tex)(int y, int xs, int xe, bool zt, uint16_t z0, uint16_t z1,
                     uint8_t u0, uint8_t u1, uint8_t v0, uint8_t v1) {
    if (tx_pending) texv_fill();
    if (xs > xe) {
        int t = xs; xs = xe; xe = t;
        uint16_t tz = z0; z0 = z1; z1 = tz;
        uint8_t tb = u0; u0 = u1; u1 = tb; tb = v0; v0 = v1; v1 = tb;
    }
    const int span = xe - xs;
    if (span <= 0) return;
    const int dz = (int)z1 - (int)z0, du = (int)u1 - (int)u0, dv = (int)v1 - (int)v0;
    const bool zs = zt && !fd_slow() && zc_load(y, xs, xe);   // the span's Z values in SRAM
    if ((zs || !zt) && fd_vram && fd_bpp == 8 && y >= vpy0 && y < vpy0 + vph && y >= 0 && y < imgh) {
        // the dots in view built in SRAM, then written as runs (a Z-hidden dot ends a run), as
        // TRI_PERSP's are: pix() a dot at a time costs about 0.4 us
        int lo = xs > vpx0 ? xs : vpx0, hi = xe - 1 < vpx0 + vpw - 1 ? xe - 1 : vpx0 + vpw - 1;
        if (lo < 0) lo = 0;
        if (hi >= imgw) hi = imgw - 1;
        if (hi - lo < 1024) {
            uint8_t *const run = span_run;
            // t = ((x - xs) << 8) / span, stepped exactly (no divide a dot): t += qs, the
            // remainder r += rs, carried when it reaches span
            const int qs = 256 / span, rs = 256 % span;
            const int n0 = (lo - xs) << 8;
            int t = n0 / span, r = n0 % span;
            const unsigned wl = tex_w_log2, wm = (1u << wl) - 1, hm = (1u << tex_h_log2) - 1;
            const uint8_t *tb = tx_base;            // (8 bits a dot: a texel's low byte is its dot)
            uint32_t nt = 0;                        // texels read
            if (!zs && tb) {                        // no Z: every dot, one run (a tight loop)
                uint8_t *o = run;
                for (int x = lo; x <= hi; x++) {
                    const int tt = t;
                    t += qs; r += rs;
                    if (r >= span) { r -= span; t++; }
                    const unsigned u = (uint8_t)(u0 + ((du * tt) >> 8)), v = (uint8_t)(v0 + ((dv * tt) >> 8));
                    *o++ = tb[(((v & hm) << wl) | (u & wm)) * 2u];
                }
                if (lo <= hi) {
                    nt = (uint32_t)(hi - lo + 1);
                    copro_work.texels += nt;
                    if (tb != texv) copro_work.mem += 2u * nt;
                    tex_run_out(y, lo, hi, run);
                }
                return;
            }
            int r0 = -1;                            // the run being built starts here
            for (int x = lo; x <= hi; x++) {
                const int tt = t;
                t += qs; r += rs;
                if (r >= span) { r -= span; t++; }
                if (zs && !zc_test(x, (uint16_t)(z0 + ((dz * tt) >> 8)))) {
                    if (r0 >= 0) { tex_run_out(y, r0, x - 1, run + (r0 - lo)); r0 = -1; }
                    continue;
                }
                const unsigned u = (uint8_t)(u0 + ((du * tt) >> 8)), v = (uint8_t)(v0 + ((dv * tt) >> 8));
                if (tb) { run[x - lo] = tb[(((v & hm) << wl) | (u & wm)) * 2u]; nt++; }
                else run[x - lo] = (uint8_t)texel((uint8_t)u, (uint8_t)v);
                if (r0 < 0) r0 = x;
            }
            copro_work.texels += nt;
            if (tb != texv) copro_work.mem += 2u * nt;
            if (r0 >= 0) tex_run_out(y, r0, hi, run + (r0 - lo));
            if (zs) zc_store();
            return;
        }
    }
    for (int x = xs; x < xe; x++) {
        const int t = ((x - xs) << 8) / span;
        const uint16_t c = texel((uint8_t)(u0 + ((du * t) >> 8)), (uint8_t)(v0 + ((dv * t) >> 8)));
        if (zs) { if (zc_test(x, (uint16_t)(z0 + ((dz * t) >> 8)))) pix(x, y, c); }
        else if (zt) pix_z(x, y, (uint16_t)(z0 + ((dz * t) >> 8)), c);
        else pix(x, y, c);
    }
    if (zs) zc_store();
}

typedef struct { int x, y, z, u, v; } vtx_t;

static void sort3(vtx_t *a, vtx_t *b, vtx_t *c) {
    vtx_t t;
    if (a->y > b->y) { t = *a; *a = *b; *b = t; }
    if (a->y > c->y) { t = *a; *a = *c; *c = t; }
    if (b->y > c->y) { t = *b; *b = *c; *c = t; }
}

// v7's scan converter: edge 1-3 against 1-2 then 2-3, 8-bit interpolants.
// kind: 0 flat, 1 flat + Z, 2 textured, 3 textured + Z.
static void UB_3D(triangle)(vtx_t p1, vtx_t p2, vtx_t p3, int kind, unsigned colour) {
    sort3(&p1, &p2, &p3);
    const int total = p3.y - p1.y;
    if (total == 0) return;
    for (int half = 0; half < 2; half++) {
        const vtx_t s = half ? p2 : p1, e = half ? p3 : p2;
        const int seg = e.y - s.y;
        if (seg == 0) continue;
        for (int y = s.y; y < e.y; y++) {
            const int tt = ((y - p1.y) << 8) / total, ts = ((y - s.y) << 8) / seg;
#define LERP8(a, b, t) ((a) + ((((b) - (a)) * (t)) >> 8))
            const int ax = LERP8(p1.x, p3.x, tt), bx = LERP8(s.x, e.x, ts);
            const int az = LERP8(p1.z, p3.z, tt), bz = LERP8(s.z, e.z, ts);
            const int au = LERP8(p1.u, p3.u, tt), bu = LERP8(s.u, e.u, ts);
            const int av = LERP8(p1.v, p3.v, tt), bv = LERP8(s.v, e.v, ts);
#undef LERP8
            switch (kind) {
            case 0: span_flat(y, ax, bx, colour); break;
            case 1: span_flat_z(y, ax, bx, (uint16_t)az, (uint16_t)bz, colour); break;
            case 2: span_tex(y, ax, bx, false, 0, 0, (uint8_t)au, (uint8_t)bu, (uint8_t)av, (uint8_t)bv); break;
            default: span_tex(y, ax, bx, true, (uint16_t)az, (uint16_t)bz, (uint8_t)au, (uint8_t)bu, (uint8_t)av, (uint8_t)bv); break;
            }
        }
    }
}

static void line2d(int x0, int y0, int x1, int y1, unsigned colour) {
    const int dx = abs(x1 - x0), dy = abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        pix(x0, y0, colour);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void line3d(int x0, int y0, uint16_t z0, int x1, int y1, uint16_t z1, unsigned colour) {
    const int dx = abs(x1 - x0), dy = abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    const int steps = dx > dy ? dx : dy;
    for (int step = 0;; step++) {
        const uint16_t z = steps > 0 ? (uint16_t)(z0 + (((int32_t)z1 - z0) * step) / steps) : z0;
        pix_z(x0, y0, z, colour);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

// The dot-at-a-time shapes' loops in SRAM: from flash, every pix() went through a long-jump stub
// dots ya..yb (ya <= yb) of column x, as pix() puts them: in SRAM (fd8) a step of a line a dot
static void col_out(int x, int ya, int yb, unsigned c) {
    if ((unsigned)(x - clip_x) >= clip_w) return;
    if (ya < clip_y) ya = clip_y;
    if (yb > clip_y + (int)clip_h - 1) yb = clip_y + (int)clip_h - 1;
    if (ya > yb) return;
    if (fd8) {
        const int base = pg_cur >= 0 ? PAGE_LINES * pg_cur : 0;
        const bool twice = pg_cur < 0 && pg_double;
        const uint32_t step = fd8_row, add = twice ? PAGE_LINES * step : 0;
        const uint32_t o0 = (uint32_t)(ya + base) * step + ((unsigned)x >> 1), o1 = (uint32_t)(yb + base) * step + ((unsigned)x >> 1);
        if (o1 + add < 0x10000u) {
            uint8_t *const b = fd8 + ((unsigned)(x & 1) << 16);
            const uint32_t n = (uint32_t)(yb - ya + 1);
            copro_work.pdots += n; copro_work.dots += twice ? 2 * n : n;
            if (twice) for (uint32_t o = o0; o <= o1; o += step) { b[o] = (uint8_t)c; b[o + add] = (uint8_t)c; }
            else for (uint32_t o = o0; o <= o1; o += step) b[o] = (uint8_t)c;
            return;
        }
    }
    for (int y = ya; y <= yb; y++) pix(x, y, c);
}
static __attribute__((noinline)) void vline(int x, int y1, int y2, unsigned c) {
    col_out(x, y1 < y2 ? y1 : y2, y1 < y2 ? y2 : y1, c);
}
static __attribute__((noinline)) void UB_HOT(rect_sides)(int x, int y, int w, int h, unsigned c) {
    if (h <= 0) return;
    col_out(x, y, y + h - 1, c); col_out(x + w - 1, y, y + h - 1, c);
}
static __attribute__((noinline)) void circle(int cx, int cy, int r, unsigned col, bool fill) {
    if (r <= 0) { pix(cx, cy, col); return; }
    int x = r, y = 0, err = 0;
    while (x >= y) {
        if (fill) {
            span_flat(cy + y, cx - x, cx + x + 1, col); span_flat(cy - y, cx - x, cx + x + 1, col);
            span_flat(cy + x, cx - y, cx + y + 1, col); span_flat(cy - x, cx - y, cx + y + 1, col);
        } else {
            pix(cx + x, cy + y, col); pix(cx + y, cy + x, col); pix(cx - y, cy + x, col); pix(cx - x, cy + y, col);
            pix(cx - x, cy - y, col); pix(cx - y, cy - x, col); pix(cx + y, cy - x, col); pix(cx + x, cy - y, col);
        }
        y++;
        if (err <= 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

// copy a w x h block of the image; overlapping moves are safe: rows in the order that keeps
// them, each row read whole into SRAM before it is written (in SRAM: a dot a call, no stub)
// dots x..x+n-1 of image line y (the page get_pix reads) into out, as get_pix reads them (0
// outside the image): 8 bits a dot in VRAM a row at a time, else get_pix each
static void UB_HOT(row_get)(int x, int y, int n, uint8_t *out) {
    if (!fd_vram || fd_bpp != 8 || y < 0 || y >= imgh) { for (int j = 0; j < n; j++) out[j] = (uint8_t)get_pix(x + j, y); return; }
    const int page = pg_cur >= 0 ? pg_cur : pg_double ? pg_draw : 0;
    const int a = x < 0 ? 0 : x, b = x + n - 1 < imgw - 1 ? x + n - 1 : imgw - 1;   // in the image
    for (int j = 0; j < a - x && j < n; j++) out[j] = 0;
    for (int j = b - x + 1 < 0 ? 0 : b - x + 1; j < n; j++) out[j] = 0;
    if (a > b) return;
    copro_work.reads += (uint32_t)(b - a + 1);
    const uint32_t yy = (uint32_t)((y + PAGE_LINES * page) & fd_hm);
    if (fd8 && yy * fd8_row + ((unsigned)b >> 1) < 0x10000u) {
        const uint8_t *const f = fd8;
        for (int c = a; c <= b; c++) out[c - x] = f[((unsigned)(c & 1) << 16) | (yy * fd8_row + ((unsigned)c >> 1))];
        return;
    }
    const uint32_t row = yy * (uint32_t)fd_lb;
    for (int c = a; c <= b; c++) out[c - x] = *fd_at(row + (uint32_t)c);
}
// dots x..x+n-1 of line y from col, as pix() puts them: clipped to the view, then runs (8 bits a
// dot, VRAM), else pix() each
static void UB_HOT(row_put)(int x, int y, int n, const uint8_t *col) {
    if (!fd_vram || fd_bpp != 8) { for (int j = 0; j < n; j++) pix(x + j, y, col[j]); return; }
    if ((unsigned)(y - clip_y) >= clip_h) return;
    const int a = x > clip_x ? x : clip_x, b = x + n - 1 < clip_x + (int)clip_w - 1 ? x + n - 1 : clip_x + (int)clip_w - 1;
    if (a > b) return;
    copro_work.pdots += (uint32_t)(b - a + 1);
    tex_run_out(y, a, b, col + (a - x));
}
static void UB_HOT(copy_block)(int sx, int sy, int dx, int dy, int w, int h) {
    if (w <= 0 || h <= 0) return;
    const bool down = dy > sy;
    uint8_t *const buf = span_run;              // (1024 dots at a time)
    for (int i = 0; i < h; i++) {
        const int row = down ? h - 1 - i : i;
        for (int c0 = 0; c0 < w; c0 += 1024) {
            const int n = w - c0 < 1024 ? w - c0 : 1024;
            row_get(sx + c0, sy + row, n, buf);
            row_put(dx + c0, dy + row, n, buf);
        }
    }
}

// TEX_GRAB: a w x h block of the image into a texture slot (PSRAM), a row at a time: read into
// SRAM, then written in words (a byte at a time to PSRAM is a transfer each)
static void UB_HOT(grab_block)(uint8_t *t, int wl, int h, int x, int y) {
    const int w = 1 << wl;
    uint8_t *const buf = span_run;
    for (int r = 0; r < h; r++) {
        row_get(x, y + r, w, buf);
        put_strided(t + (r << wl), buf, 1, w);
    }
}

// ---------------------------------------------------------------- the CPC canvas
// The screen byte at byte column `bcol` (0..2*R1-1) of character row `row`, raster line r,
// for screen start canvas_ma and R1 = canvas_r1: the CRTC's MA -> address mapping, within
// the 16K page. A CRTC character is TWO bytes (v7 counted one, so every other byte was lost).
static uint16_t canvas_offset(int bcol, int row, int raster) {
    const unsigned ma = (unsigned)(canvas_ma + row * canvas_r1 + (bcol >> 1)) & 0x3FFF;
    return (uint16_t)((((ma & 0x3FF) << 1) | (unsigned)(bcol & 1) | ((unsigned)(raster & 7) << 11)) & 0x3FFF);
}

// The bytes changed, a bit a byte, for two screen buffers (|CSHOW copies only these).
// A byte, not a block: a diagonal line touches a byte on each of 200 raster lines, and in
// 32-byte blocks that was nearly the whole screen.
static uint32_t dirty[2][16384 / 32];
static bool canvas_quiet;                       // drawing into a scratch copy: nothing marked
static void mark(uint16_t off) {
    const unsigned b = off & 0x3FFFu;
    dirty[0][b >> 5] |= 1u << (b & 31);
    dirty[1][b >> 5] |= 1u << (b & 31);
}
static void mark_all(void) { memset(dirty, 0xFF, sizeof dirty); }
// bytes off..off+k-1 changed (within the 16K), a word of the map at a time
static void mark_range(unsigned off, unsigned k) {
    while (k) {
        const unsigned w = off >> 5, b = off & 31;
        const unsigned n = 32 - b < k ? 32 - b : k;
        const uint32_t m = (n == 32 ? 0xFFFFFFFFu : ((1u << n) - 1u)) << b;
        dirty[0][w] |= m; dirty[1][w] |= m;
        off += n; k -= n;
    }
}
static bool is_dirty(int b, unsigned i) { return dirty[b][i >> 5] >> (i & 31) & 1u; }

static void clear_dirty(int b, unsigned k) { dirty[b][k >> 5] &= ~(1u << (k & 31)); }

// CANVAS_DIRTY with b1 set: the compact list, for the Z80 loop in the ROM's show_dirty. High
// byte first: a lone byte is its screen address (b6 set: buffer 0 is the screen at &C000,
// buffer 1 at &4000), then its value, about 20 us on the CPC; a run is its offset (0-&3F), low
// byte, length (1-255), LDIRed from the canvas ROM: about 49 us and 6 a byte. Then &81 (all
// done) or &80 (the list is full: ask again). Up to 300 entries a list.
static void canvas_dirty_compact(int b) {
    const uint8_t *c = canvas;
    const unsigned page = b ? 0x40u : 0xC0u;
    int room = 300;
    unsigned i = 0;
    while (c && i < 16384) {
        if (!dirty[b][i >> 5]) { i = (i | 31) + 1; continue; }
        if (!is_dirty(b, i)) { i++; continue; }
        unsigned end = i + 1, nd = 1;               // [i, end): gaps of up to 8 clean bytes joined
        for (;;) {
            unsigned g = 0;
            while (g < 9 && end + g < 16384 && !is_dirty(b, end + g)) g++;
            if (g < 9 && end + g < 16384) { end += g + 1; nd++; continue; }
            break;
        }
        if (20u * nd <= 49u + 6u * (end - i)) {     // cheaper as lone bytes
            for (unsigned k = i; k < end; k++) {
                if (!is_dirty(b, k)) continue;
                if (!room) { res8(0x80); return; }
                res8((uint8_t)((k >> 8) | page)); res8((uint8_t)k); res8(c[k]);
                clear_dirty(b, k); room--;
            }
        } else {
            for (unsigned k = i; k < end; ) {
                if (!room) { res8(0x80); return; }
                const unsigned n = end - k > 255 ? 255 : end - k;
                res8((uint8_t)(k >> 8)); res8((uint8_t)k); res8((uint8_t)n);
                for (unsigned q = k; q < k + n; q++) clear_dirty(b, q);
                k += n; room--;
            }
        }
        i = end;
    }
    res8(0x81);
}

// BUS_SHOW: the changed bytes for the card to write itself (cpcbus.c, CPCBUS_LIST)
static uint8_t show_b, show_page;
static unsigned show_at;                        // the next word of dirty[] to look at, and 1 (0: none looked at)
static uint32_t UB_FAST(show_list)(uint32_t *out, uint32_t max) {
    const uint8_t *c = canvas;
    uint32_t n = 0;
    if (!show_at) show_at = 1;
    while (c && show_at <= 16384 / 32) {
        uint32_t w = dirty[show_b][show_at - 1];
        while (w && n < max) {
            const unsigned i = (show_at - 1) << 5 | (unsigned)__builtin_ctz(w);
            w &= w - 1;
            out[n++] = (uint32_t)show_page << 16 | i << 8 | c[i];
        }
        dirty[show_b][show_at - 1] = w;
        if (w) return n;
        show_at++;
    }
    return n;
}

static void canvas_put(uint16_t off, uint8_t v) {
    copro_work.canvas++;
    uint8_t *c = canvas;
    if (c) { c[off & 0x3FFF] = v; mark(off); }
}

static void canvas_rmw(uint16_t off, uint8_t mask, uint8_t bits) {
    copro_work.canvas++;
    uint8_t *c = canvas;
    if (!c) return;
    const uint8_t old = c[off & 0x3FFF], v = (uint8_t)((old & ~mask) | (bits & mask));
    if (v != old) { c[off & 0x3FFF] = v; if (!canvas_quiet) mark(off); }
}

static void cpc_plot(int mode, int x, int y, uint8_t ink);
// dots x0..x1 of canvas line y in one ink: each byte once (its dots' bits as cpc_plot sets them)
static void cpc_hspan(int mode, int y, int x0, int x1, uint8_t ink) {
    if (y < 0 || y >= 200) return;
    const int dpb = mode == 0 ? 2 : mode == 1 ? 4 : 8;
    const int maxx = mode == 0 ? 160 : mode == 1 ? 320 : 640;
    if (x0 < 0) x0 = 0;
    if (x1 >= maxx) x1 = maxx - 1;
    if (x0 > x1) return;
    copro_work.spans++;
    uint8_t all, dot[8];                        // all the byte's dots in this ink; each dot's mask
    if (mode == 0) {
        const uint8_t i = ink & 15;
        const uint8_t b = (uint8_t)(((i & 1) << 7) | ((i & 2) << 2) | ((i & 4) << 3) | ((i & 8) >> 2));
        all = (uint8_t)(b | b >> 1); dot[0] = 0xAA; dot[1] = 0x55;
    } else if (mode == 1) {
        all = 0;
        for (int n = 0; n < 4; n++) {
            all |= (uint8_t)(((ink & 1) << (7 - n)) | (((ink >> 1) & 1) << (3 - n)));
            dot[n] = (uint8_t)((0x80 >> n) | (0x08 >> n));
        }
    } else {
        all = (ink & 1) ? 0xFF : 0;
        for (int n = 0; n < 8; n++) dot[n] = (uint8_t)(0x80 >> n);
    }
    const int b0 = x0 / dpb, b1 = x1 / dpb;
    for (int bc = b0; bc <= b1; bc++) {
        uint8_t m = 0xFF;                       // a byte in the middle: all its dots
        if (bc == b0 || bc == b1) {             // an end: the dots in the span
            const int a = bc * dpb > x0 ? bc * dpb : x0, z = bc * dpb + dpb - 1 < x1 ? bc * dpb + dpb - 1 : x1;
            m = 0;
            for (int x = a; x <= z; x++) m |= dot[x - bc * dpb];
        }
        canvas_rmw(canvas_offset(bc, y >> 3, y), m, all);
    }
}
static void cpc_plot(int mode, int x, int y, uint8_t ink) {
    if (y < 0 || y >= 200 || x < 0) return;
    if (mode == 0) {                            // 2 dots a byte (measured with BASIC's PLOT):
        if (x >= 160) return;                   // left dot ink bits 0,1,2,3 -> byte bits 7,3,5,1,
        const uint8_t i = ink & 15;             // right dot -> 6,2,4,0. (v7 had them mixed up.)
        uint8_t b = (uint8_t)(((i & 1) << 7) | ((i & 2) << 2) | ((i & 4) << 3) | ((i & 8) >> 2));
        if (x & 1) b >>= 1;
        canvas_rmw(canvas_offset(x >> 1, y >> 3, y), (x & 1) ? 0x55 : 0xAA, b);
    } else if (mode == 1) {                     // 4 dots a byte: dot n, ink bit 0 -> byte bit 7-n,
        if (x >= 320) return;                   // ink bit 1 -> 3-n. (v7 had the two swapped.)
        const int n = x & 3;
        const uint8_t b = (uint8_t)(((ink & 1) << (7 - n)) | (((ink >> 1) & 1) << (3 - n)));
        canvas_rmw(canvas_offset(x >> 2, y >> 3, y), (uint8_t)((0x80 >> n) | (0x08 >> n)), b);
    } else {                                    // 8 dots a byte
        if (x >= 640) return;
        const uint8_t m = (uint8_t)(0x80 >> (x & 7));
        canvas_rmw(canvas_offset(x >> 3, y >> 3, y), m, (ink & 1) ? m : 0);
    }
}

// The ink of a canvas dot (the reverse of cpc_plot), 0 outside the screen
static int cpc_get(int mode, int x, int y) {
    const uint8_t *c = canvas;
    if (!c || y < 0 || y >= 200 || x < 0) return 0;
    if (mode == 0) {
        if (x >= 160) return 0;
        uint8_t b = c[canvas_offset(x >> 1, y >> 3, y)];
        if (x & 1) b <<= 1;
        return (b >> 7 & 1) | (b >> 2 & 2) | (b >> 3 & 4) | (b << 2 & 8);
    }
    if (mode == 1) {
        if (x >= 320) return 0;
        const int n = x & 3;
        const uint8_t b = c[canvas_offset(x >> 2, y >> 3, y)];
        return (b >> (7 - n) & 1) | (b >> (3 - n) & 1) << 1;
    }
    if (x >= 640) return 0;
    return c[canvas_offset(x >> 3, y >> 3, y)] >> (7 - (x & 7)) & 1;
}

static void cpc_line(int mode, int x0, int y0, int x1, int y1, uint8_t ink) {
    const int dx = abs(x1 - x0), dy = abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        cpc_plot(mode, x0, y0, ink);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

// ---------------------------------------------------------------- fonts and text
extern const uint8_t font_ub8[2048];
#define FONT_MEM   0x380000u                    // card memory: fonts 1-7, 2K each
#define FONT_STORE 0u                           // flash store: font n at n * 4K ("UBF1" + 2K)
static uint8_t font_have;                       // bit n: font n has been written

static const uint8_t *font_data(int n) {
    if (n <= 0 || n > 7 || !(font_have & (1u << n))) return font_ub8;
    const uint8_t *p = mem_ptr(FONT_MEM + (uint32_t)n * 2048u);
    return p ? p : font_ub8;
}

typedef struct { unsigned fg, bg; bool clear; int mode; } text_style_t;
// One character: each of its 8x8 dots, each scale x scale, set (fg) or not (bg, unless clear),
// on the V9990 or the canvas. In SRAM, the glyph's 8 bytes read once (fonts 1-7 are in PSRAM),
// each dot a direct call: no function pointer, no stub.
static void UB_HOT(glyph)(const uint8_t *font, uint8_t ch, int x, int y, int scale, int wide, bool v9990, const text_style_t *st) {
    uint8_t g[8];
    for (int r = 0; r < 8; r++) g[r] = font[ch * 8 + r];
    const unsigned fg = st->fg, bg = st->bg;
    const bool clear = st->clear;
    const int mode = st->mode;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < wide; c++) {
            const bool on = g[r] & (0x80 >> c);
            if (!on && clear) continue;
            const unsigned col = on ? fg : bg;
            for (int sy = 0; sy < scale; sy++)
                for (int sx = 0; sx < scale; sx++) {
                    const int px = x + c * scale + sx, py = y + r * scale + sy;
                    if (v9990) pix(px, py, col); else cpc_plot(mode, px, py, (uint8_t)col);
                }
        }
}

// a string; 13 starts a new line under the first character. scale b4-6: how many dots nearer than 8 the
// characters are (each only that wide too): a narrow font, FONT_WRITE's, set closer
static void text(int x, int y, int scale, int font, uint32_t len, bool v9990, const text_style_t *st) {
    const uint8_t *f = font_data(font);
    const int wide = 8 - (scale >> 4 & 7);
    scale &= 15;
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    const int x0 = x;
    for (uint32_t i = 0; i < len; i++) {
        const uint8_t ch = a8();
        if (ch == 13) { x = x0; y += 8 * scale; continue; }
        glyph(f, ch, x, y, scale, wide, v9990, st);
        x += wide * scale;
    }
}

static void font_save(int n) {
    if (n <= 0 || n > 7 || !(font_have & (1u << n))) { flags |= COPRO_ST_OVF; return; }
    uint8_t *rec = copro_scratch();             // 4K of SRAM (flash writing cannot read PSRAM)
    memset(rec, 0xFF, 4096);
    memcpy(rec, "UBF1", 4);
    memcpy(rec + 4, font_data(n), 2048);
    if (!hal_store_write(FONT_STORE + (uint32_t)n * 4096u, rec, 4096)) flags |= COPRO_ST_OVF;
}

// The card's settings (CMD_CONFIG) kept in flash: "UBH1", output, shape, what starts, the logo,
// HDMI sound, the jingle, |GFX's colours (&FF, as in a record from before there were those: the usual)
#include "sound.h"
#define SET_STORE (8u * 4096u)                  // (after the fonts' eight)
static bool hc_mode;                            // setting 8: |GFX in 32768 colours
static void vol_set(int i, uint8_t percent) { sound_gain[i] = (uint16_t)((percent * 128u + 50u) / 100u); }
static int vol_get(int i) { return (int)((sound_gain[i] * 100u + 64u) / 128u); }
void copro_settings_load(void) {                // power-on (the card: main.c, before the DVI starts)
#if !(defined(UB_DEVICE) && UB_DEVICE)
    { const char *e = getenv("CPCSE_UB_COLOURS"); if (e) { hc_mode = *e == '1'; return; } }   // (the emulator's tests: setting 8 alone)
#endif
    const uint8_t *r = hal_store_read(SET_STORE);
    if (!r || memcmp(r, "UBH1", 4) != 0) return;
    cpcvid_output = r[4] < DVI_OUTPUTS ? r[4] : 0;
    cpcvid_shape = r[5] < 3 ? r[5] : 0;
    cpcvid_start = r[6] < 3 ? r[6] : 0;
    splash_wanted = r[7] != 0;
    if (!splash_wanted) splash_on = false;
    sound_hdmi = r[8] != 0;                     // (&FF: on)
    sound_jingle_on = r[9] != 0;
    hc_mode = r[10] == 1;                       // (&FF: off)
    for (int i = 0; i < VOLS; i++) vol_set(i, r[11 + i] <= 200 ? r[11 + i] : 100);
}
bool copro_setting_set(int item, uint8_t v) {
    if (item >= 9 && item < 9 + VOLS) { if (v > 200) return false; vol_set(item - 9, v); return true; }
    switch (item) {
    case 0: if (v >= DVI_OUTPUTS) return false; cpcvid_output = v; return true;
    case 1: if (v > 2) return false; cpcvid_shape = v; return true;
    case 2: if (v > 2) return false; cpcvid_start = v; return true;
    case 3: if (v > 1) return false; splash_wanted = v != 0; return true;
    case 5: if (v != 50 && v != 60) return false; cpcvid_output = (uint8_t)dvi_at_rate(cpcvid_output, v); return true;
    case 6: if (v > 1) return false; sound_hdmi = v != 0; return true;
    case 7: if (v > 1) return false; sound_jingle_on = v != 0; return true;
    case 8: if (v > 1) return false; hc_mode = v != 0; return true;
    default: return false;
    }
}
int copro_setting_get(int item) {
    if (item >= 9 && item < 9 + VOLS) return vol_get(item - 9);
    switch (item) {
    case 0: return cpcvid_output;
    case 1: return cpcvid_shape;
    case 2: return cpcvid_start;
    case 3: return splash_wanted;
    case 5: return dvi_rate(cpcvid_output);
    case 6: return sound_hdmi;
    case 7: return sound_jingle_on;
    case 8: return hc_mode;
    case 4: {
        const uint8_t *r = hal_store_read(SET_STORE);
        const bool any = r && memcmp(r, "UBH1", 4) == 0;
        for (int i = 0; i < VOLS; i++) if (vol_get(i) != (any && r[11 + i] <= 200 ? r[11 + i] : 100)) return 0;
        if (!any) return !cpcvid_output && !cpcvid_shape && !cpcvid_start && splash_wanted && sound_hdmi && sound_jingle_on && !hc_mode;
        return r[4] == cpcvid_output && r[5] == cpcvid_shape && (r[6] < 3 ? r[6] : 0) == cpcvid_start && (r[7] != 0) == splash_wanted
            && (r[8] != 0) == sound_hdmi && (r[9] != 0) == sound_jingle_on && (r[10] == 1) == hc_mode;
    }
    default: return -1;
    }
}
bool copro_settings_save(void) {
    uint8_t *rec = copro_scratch();
    memset(rec, 0xFF, 4096);
    memcpy(rec, "UBH1", 4);
    rec[4] = cpcvid_output; rec[5] = cpcvid_shape; rec[6] = cpcvid_start; rec[7] = splash_wanted;
    rec[8] = sound_hdmi; rec[9] = sound_jingle_on; rec[10] = hc_mode;
    for (int i = 0; i < VOLS; i++) rec[11 + i] = (uint8_t)vol_get(i);
    return hal_store_write(SET_STORE, rec, 4096);
}

void copro_init(void) {                        // power-on: the fonts saved in flash
    copro_settings_load();
    font_have = 0;
    for (int n = 1; n <= 7; n++) {
        const uint8_t *r = hal_store_read(FONT_STORE + (uint32_t)n * 4096u);
        uint8_t *dst = mem_ptr(FONT_MEM + (uint32_t)n * 2048u);
        if (r && dst && memcmp(r, "UBF1", 4) == 0) { memcpy(dst, r + 4, 2048); font_have |= (uint8_t)(1u << n); }
    }
}

// ---------------------------------------------------------------- sprites and moving objects
#define SPR_MAX  64
#define SPR_MEM  0x400000u                      // card memory: shape n at n * 4K (64 x 64 max)
#define OBJ_MAX  16
#define OBJ_MEM  0x440000u                      // card memory: what object n hides, n * 4K
#define SPR_MASK 0x480000u                      // card memory: shape n's mask at n * 4K (1 = drawn)
typedef struct { uint8_t w, h, key, defined; } spr_t;
typedef struct { uint8_t id, target[2]; bool drawn[2]; int16_t x, y, dx[2], dy[2]; uint8_t dw[2], dh[2];
                 int16_t vx, vy, bx0, by0, bx1, by1; } obj_t;   // [page]: what each V9990 page holds
static spr_t spr[SPR_MAX];
static obj_t obj[OBJ_MAX];
static uint8_t spr_map[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };

static uint8_t *spr_data(int id) { return mem_ptr(SPR_MEM + (uint32_t)id * 4096u); }
static uint8_t *spr_mask(int id) { return mem_ptr(SPR_MASK + (uint32_t)id * 4096u); }

static void spr_reset(void) {
    memset(spr, 0, sizeof spr);
    for (int i = 0; i < OBJ_MAX; i++) { obj[i].id = 255; obj[i].drawn[0] = obj[i].drawn[1] = false; obj[i].vx = obj[i].vy = 0; }
    for (int i = 0; i < 16; i++) spr_map[i] = (uint8_t)i;
}

// a dot on a target: 0 = the V9990, 1-3 = the canvas in mode 0-2
static void tdot(int target, int x, int y, unsigned v) {
    if (target == 0) pix(x, y, v); else cpc_plot(target - 1, x, y, (uint8_t)v);
}
static unsigned tget(int target, int x, int y) {
    return target == 0 ? get_pix(x, y) : (unsigned)cpc_get(target - 1, x, y);
}

static void spr_draw(int id, int x, int y, int target) {
    if (id < 0 || id >= SPR_MAX || !spr[id].defined) return;
    const uint8_t *d = spr_data(id), *m = spr_mask(id);
    if (!d || !m) return;
    // A dot is drawn when SPR_ROW gave it a digit (its mask byte), whatever its value, or when
    // it is not the key (shapes written straight into card memory). "." stays see-through.
    // (each row's shape and mask read into SRAM first, as words: PSRAM a byte at a time is a
    // transfer each)
    const int w = spr[id].w, h = spr[id].h;
    const uint8_t key = spr[id].key;
    uint8_t dr[64], mr[64];
    for (int r = 0; r < h; r++) {
        get_run(dr, d + r * w, w);
        get_run(mr, m + r * w, w);
        for (int c = 0; c < w; c++)
            if (mr[c] || dr[c] != key) {
                if (target == 0) pix(x + c, y + r, dr[c]); else cpc_plot(target - 1, x + c, y + r, dr[c]);
            }
    }
}

// one step of a moving object's own motion, bouncing off its box
static int16_t obj_step(int16_t p, int16_t *v, int16_t lo, int16_t hi) {
    int n = p + *v;
    if (hi >= lo) {
        if (n < lo) { *v = (int16_t)-*v; n = lo + (lo - n); if (n > hi) n = hi; }
        else if (n > hi) { *v = (int16_t)-*v; n = hi - (n - hi); if (n < lo) n = lo; }
    }
    return (int16_t)(n < -32000 ? -32000 : n > 32000 ? 32000 : n);
}

static void obj_draw_all(int target) {
    for (int n = 0; n < OBJ_MAX; n++) {         // the objects that move by themselves
        obj_t *o = &obj[n];
        if (o->vx) o->x = obj_step(o->x, &o->vx, o->bx0, o->bx1);
        if (o->vy) o->y = obj_step(o->y, &o->vy, o->by0, o->by1);
    }
    // The page drawn: the hidden one when the V9990 is double buffered, else page 0 (the canvas
    // has one page: its double buffer is the CPC's two screens).
    const int p = target == 0 && pg_double ? pg_draw : 0;
    for (int n = OBJ_MAX - 1; n >= 0; n--) {    // put back what each one hid, last drawn first:
        obj_t *o = &obj[n];                     // in this page; a hidden one in both
        const bool gone = o->id >= SPR_MAX || !spr[o->id].defined;
        for (int q = 0; q < 2; q++) {
            if (!o->drawn[q] || (q != p && !gone)) continue;
            const uint8_t *save = mem_ptr(OBJ_MEM + (uint32_t)q * 0x10000u + (uint32_t)n * 4096u);
            pg_cur = o->target[q] == 0 ? q : -1;
            for (int r = 0; r < o->dh[q]; r++)
                for (int c = 0; c < o->dw[q]; c++) tdot(o->target[q], o->dx[q] + c, o->dy[q] + r, save[r * o->dw[q] + c]);
            o->drawn[q] = false;
        }
    }
    pg_cur = target == 0 ? p : -1;
    for (int n = 0; n < OBJ_MAX; n++) {         // keep what is under each one, then draw it
        obj_t *o = &obj[n];
        if (o->id >= SPR_MAX || !spr[o->id].defined) continue;
        const spr_t *s = &spr[o->id];
        uint8_t *save = mem_ptr(OBJ_MEM + (uint32_t)p * 0x10000u + (uint32_t)n * 4096u);
        for (int r = 0; r < s->h; r++)
            for (int c = 0; c < s->w; c++) save[r * s->w + c] = (uint8_t)tget(target, o->x + c, o->y + r);
        spr_draw(o->id, o->x, o->y, target);
        o->drawn[p] = true; o->target[p] = (uint8_t)target;
        o->dx[p] = o->x; o->dy[p] = o->y; o->dw[p] = s->w; o->dh[p] = s->h;
    }
    pg_cur = -1;
}

static bool obj_hit(int a, int b) {
    if (a < 0 || b < 0 || a >= OBJ_MAX || b >= OBJ_MAX) return false;
    const obj_t *p = &obj[a], *q = &obj[b];
    if (p->id >= SPR_MAX || q->id >= SPR_MAX || !spr[p->id].defined || !spr[q->id].defined) return false;
    return p->x < q->x + spr[q->id].w && q->x < p->x + spr[p->id].w
        && p->y < q->y + spr[q->id].h && q->y < p->y + spr[p->id].h;
}

// ---------------------------------------------------------------- 3D wireframe models
static double target_aspect(int target);       // (Mandelbrot section)
static void mandel_size(int target, int *cols, int *rows);
// ---------------------------------------------------------------- textures, perspective correct
// 16 texture slots of up to 128 x 128 dots, a byte each (a V9990 dot value), in card memory.
// A triangle is drawn with 1/w, u/w and v/w interpolated across the screen and divided at
// every dot, so a texture stays straight in depth (TRI_TEXTURED is v7's straight-line one).
#define TEXS_MEM  0x520000u                     // card memory: slot n at n * 16K
#define TEXS_MAX  16
#define MODEL_UV_MEM 0x4C8000u                  // card memory: model n's face UVs at n * 512
static uint8_t texs_wl[TEXS_MAX], texs_hl[TEXS_MAX];   // log2 of the size; 255: not defined
static int texc_slot = -1;                      // the texture copied to SRAM (texs_fast), or -1
static void texs_reset(void) { memset(texs_wl, 255, sizeof texs_wl); memset(texs_hl, 255, sizeof texs_hl); texc_slot = -1; }
static uint8_t *texs_data(int slot) { return slot >= 0 && slot < TEXS_MAX ? mem_ptr(TEXS_MEM + (uint32_t)slot * 16384u) : 0; }
// The texture being drawn, copied to SRAM once (up to 16K: 128 x 128): its texels read at random
// would each be a PSRAM transfer (about 215 ns; SRAM about 5). Forgotten when the slot's texture
// can change (TEX_DEF, TEX_GRAB, a MEM_WRITE that reaches the slots).
#define TEXC_MAX 16384u                         // (128 x 128)
#define texc texv                               // one buffer for both copies (16K of SRAM back
                                                // for the maths engine's code): each drops the other
static void texc_forget(void) { texc_slot = -1; }
bool copro_idle(void) { return cmdq_r == cmdq_w && !executing; }
void copro_mem_changed(void) { texv_hi = 0; texc_slot = -1; if (tx_base == texv) tx_base = 0; }
// the texture copy's 16K, lent out (between commands: the next command copies again if it needs it)
uint8_t *copro_scratch(void) { place_3d(); scope_off(); copro_mem_changed(); return texv; }
static const uint8_t *UB_NEAR(5, texs_fast)(int slot) {
    const uint8_t *t = texs_data(slot);
    if (!t || texs_wl[slot] == 255) return t;
    const uint32_t n = 1u << texs_wl[slot] << texs_hl[slot];
    if (n > TEXC_MAX) return t;                 // too big for the copy: straight from PSRAM
    if (texc_slot != slot) {
        scope_off();
        if (((uintptr_t)t & 3) == 0) { hal_dma_copy32(texc, t, n / 4); hal_dma_wait(); }   // (DMA: a little quicker than the CPU)
        else memcpy(texc, t, n);
        for (uint32_t i = n & ~3u; i < n; i++) texc[i] = t[i];
        texv_hi = 0;                            // v7's copy was here
        if (tx_base == texv) tx_base = 0;
        texc_slot = slot;
    }
    return texc;
}
static int log2_size(int v) { for (int k = 0; k <= 7; k++) if (v == 1 << k) return k; return -1; }

static struct {
    float ex, ey, ez;                           // the eye
    float r[3], u[3], f[3];                     // right, up, forward
    float focal, cx, cy, near_, fog0, fog1;
    unsigned haze;
} wcam = { 0, 0, 0, { 0, -1, 0 }, { 0, 0, 1 }, { 1, 0, 0 }, 128, 128, 106, 4, 1e9f, 2e9f, 0 };
typedef struct { float x, y, w, u, v; } pvtx_t;   // screen x y, depth w (> 0), texels u v
static bool tp_sub;                             // the 3D world's: exact every 16 dots, straight between
static int tp_key = -1;                         // (with tp_sub) a texel of this value is see-through
static int tp_mip;                              // (with tp_sub) the texture's mipmap level drawn (0: the texture)
static const uint8_t *wsf_ftab;                 // W_OPTIONS b0: 8 haze tables (256 each), picked every 16 dots
static float wsf_f0, wsf_k;                     // (by the depth: (depth - fog0) x wsf_k, 0-7.99)
static const uint8_t *texs_mip(int slot, int l);
static uint8_t d2_mode;                         // DRAW_MODE
static int mip_pick(int slot, float tex_per_dot);
static int texm_n_of(int slot);
static int texm_key_of(int slot);
static uint8_t w_slot_now[16];                  // (copro_world2.inc: TEX_ANIM's slot this frame)
static UB_3D_DATA float w_su[16], w_sv[16];                // (TEX_SCROLL's slide)

// The 3D world's span (tri_persp, tp_sub): w, u, v and Z exact at every 16th dot and straight
// between (the divides a dot were most of a dot's time); Z tested against the span's Z values
// (zc_load: all of x0..x1, in view), the dots that pass written as runs. Everything the dot loop
// needs in registers: no global read a dot. A plain colour: its runs filled, no texel buffer.
static void __attribute__((noinline)) UB_3D(w_span)(int y, int x0, int x1, float ic, float uc, float vc, float di, float du, float dv,
                                             const uint8_t *tex, int wl, int hm, int wm, const uint8_t *lut, unsigned colour) {
    uint8_t *const run = span_run - x0;         // run[x]
    uint16_t *const zb = zc - zc_lo;            // zb[x]
    const int key = tp_key;
    const uint8_t *const ftab = wsf_ftab;
    const unsigned colour0 = colour;
    const uint8_t *ft = 0;
    const int ya = pg_cur >= 0 ? y + PAGE_LINES * pg_cur : y;
    const int yb = pg_cur < 0 && pg_double ? y + PAGE_LINES : -1;   // (the other page too)
    int rs = -1, first = 1 << 30, last = -1;
    uint32_t texels = 0;
#define W_RUN(xe) do { if (tex) { fd_run8(ya, rs, (xe), run + rs); if (yb >= 0) fd_run8(yb, rs, (xe), run + rs); } \
                       else { fd_span(ya, rs, (xe), colour); if (yb >= 0) fd_span(yb, rs, (xe), colour); } \
                       if (rs < first) first = rs; last = (xe); rs = -1; } while (0)
    float ica = ic > 1e-9f ? ic : 1e-9f;
    float wa = 1.0f / ica, za = 65535.0f / (1.0f + 16.0f * ica);
    if (za > 65534.0f) za = 65534.0f;
    for (int x = x0; x <= x1; ) {
        const int n = x1 - x + 1 < 16 ? x1 - x + 1 : 16;
        const float ic2 = ic + di * n, uc2 = uc + du * n, vc2 = vc + dv * n;
        const float icb = ic2 > 1e-9f ? ic2 : 1e-9f;
        const float wb = 1.0f / icb;
        float zb2 = 65535.0f / (1.0f + 16.0f * icb);
        if (zb2 > 65534.0f) zb2 = 65534.0f;
        const float rn = n == 16 ? 0.0625f : 1.0f / n;
        const float dzs = (zb2 - za) * rn;
        float zs = za;
        const int xe = x + n;
        if (ftab) {                             // the haze here: by the depth at the block's start
            const float q = (wa * 8.0f - wsf_f0) * wsf_k;
            ft = ftab + ((q <= 0.0f ? 0 : q >= 7.0f ? 7 : (int)q) << 8);
            if (!tex) { const unsigned nc = ft[colour0]; if (nc != colour) { if (rs >= 0) W_RUN(x - 1); colour = nc; } }
        }
        if (!tex) {
            for (; x < xe; x++, zs += dzs) {
                const unsigned z = (unsigned)(int)zs;
                if (z < zb[x]) { zb[x] = (uint16_t)z; if (rs < 0) rs = x; }
                else if (rs >= 0) W_RUN(x - 1);
            }
        } else {
            const float ua = uc * wa, va = vc * wa;
            const float dus = (uc2 * wb - ua) * rn, dvs = (vc2 * wb - va) * rn;
            float us = ua + 65536.0f, vs = va + 65536.0f;   // (+65536: never below 0, a whole number of any texture)
            for (; x < xe; x++, us += dus, vs += dvs, zs += dzs) {
                const unsigned col = tex[(((int)vs & hm) << wl) | ((int)us & wm)];
                const unsigned z = (unsigned)(int)zs;
                if ((int)col == key || z >= zb[x]) {   // see-through (no Z), or behind
                    if (rs >= 0) W_RUN(x - 1);
                    continue;
                }
                zb[x] = (uint16_t)z;
                texels++;
                const unsigned c2 = lut ? lut[col] : col;
                run[x] = (uint8_t)(ft ? ft[c2] : c2);
                if (rs < 0) rs = x;
            }
        }
        ic = ic2; uc = uc2; vc = vc2; wa = wb; za = zb2;
    }
    if (rs >= 0) W_RUN(x1);
#undef W_RUN
    copro_work.texels += texels;
    if (last >= 0) {
        if (first - zc_lo < zc_d0) zc_d0 = first - zc_lo;
        if (last - zc_lo > zc_d1) zc_d1 = last - zc_lo;
    }
    zc_store();
}

// The same span in BD16: its colours (a texture's texels, a plain colour, or the ground's colour map)
// as 5 bits each of G R B, lit by w16_k (0-32) and hazed dot by dot. Three fields in one word (E16), so one
// multiply does all three.
static const uint16_t *w16_map;                 // (copro_terrain.inc) a level's colour map, 64 x 64, blended between its texels
static int w16_k = 32;
#define E16_MASK 0x03E07C1Fu
#define E16(c) (((uint32_t)(c) | (uint32_t)(c) << 16) & E16_MASK)
#define W16_LIGHT 0x03807416u                   // red 28, green 29, blue 22: what the ground's light grains go to
#define E16_1 0x00200401u                       // 1/32 of a step in each field
// the map's fine detail: noise with a value each quarter of a texel, blended between, strong close by and gone
// where a dot covers more than one of its values (w16_far: that depth, squared, as 1 over it)
static float w16_far;
// the ring's edge: from 20 texels from the eye (w16_eu, w16_ev: its texel, x 65536, as us and vs are) the colour goes
// over to the next level's map (w16_map2: half as many texels, its place there w16_ku, w16_kv), all of it from 28
static const uint16_t *w16_map2;
static int w16_eu, w16_ev, w16_ku, w16_kv;
static const int8_t w16_grain[32][32] = {
    { 60, 49, -27, -124, -112, 104, -42, -102, -19, 103, 69, -90, 54, 115, 10, -11, 99, -94, -98, 115, 58, -62, 50, 12, 15, 46, 80, 114, -14, -76, 52, -8 },
    { -58, -28, 110, 48, -82, 98, -85, -67, -12, -32, -7, -7, 70, 80, -25, -1, 75, 29, -32, -116, -99, -78, 73, -111, 25, -87, 114, -92, 95, -82, 46, -9 },
    { 76, -56, -110, 66, -74, 68, -123, -14, 40, 79, -110, 68, -115, 54, 75, 96, -40, 10, -27, 82, -49, -51, -101, 31, -17, 116, 65, 70, -49, 91, -72, 76 },
    { 22, 31, 30, -24, -26, 91, 23, 102, -32, -93, 22, -23, -91, -3, 16, 23, 84, -57, 8, 104, 53, 100, 88, 125, 12, 54, 105, 46, 5, 41, 72, -89 },
    { 114, -75, 46, 75, -118, 65, 118, 9, 59, 117, 81, 46, 17, -76, 21, 41, -30, -25, 19, 54, 58, 22, -26, -13, 119, 92, -17, 25, 52, -34, -126, -93 },
    { -66, 106, -64, -81, 45, 41, -91, -1, 73, 57, -4, 83, 27, -66, -41, 83, 96, -7, -58, -19, 21, -94, 41, 57, -33, -76, -55, 82, -117, -108, 72, -48 },
    { -93, -108, 39, 109, 21, -3, 48, -50, -2, 116, -95, -71, 108, -2, -107, -36, 117, -77, -106, -114, 27, 27, -31, -55, -60, 74, 113, 112, -84, 48, -56, -6 },
    { 65, 74, 99, -122, -39, -126, -81, -92, 3, -126, 99, -52, 83, -62, -105, -101, 64, -89, 96, -82, -43, -122, 16, 65, -118, -50, -93, 113, 108, 89, -2, -57 },
    { -37, 120, 118, -111, 53, 44, 103, -90, -46, 54, -96, 88, -24, -97, -21, 23, 30, -9, -45, 28, 11, 0, 99, -84, 2, -3, -105, 116, 33, 27, -93, -40 },
    { 108, 37, -51, -38, 41, -117, -46, -91, 25, 78, 125, 53, -109, 10, 19, -100, 77, -25, 61, 89, -2, 35, 50, -77, 31, -60, 17, 51, 17, -58, 123, -46 },
    { -49, -63, 24, -76, -78, 118, -75, -3, 28, 39, -71, -93, -66, -34, 103, -63, 96, 58, 100, 79, 58, -83, 43, -65, -103, 87, -77, -32, 70, -107, 35, 119 },
    { -66, -70, -115, 68, 80, -58, 56, 87, -45, -94, 69, 125, 3, 92, -52, 16, 53, 55, -95, 108, 96, -102, -83, 120, -92, 84, -115, 10, 109, 29, -123, 98 },
    { 80, 110, 70, 116, -104, -16, -25, 13, 19, -112, 41, -72, 109, 35, 69, 125, -66, 29, -14, 122, 50, -87, -31, 105, 110, 116, 3, 101, 29, 90, -13, 29 },
    { -56, 10, 87, -117, 29, -104, -64, -35, 75, -32, 45, 36, 20, 114, 99, 95, -96, 18, -12, -105, 50, -50, -67, -3, -53, -124, 33, -126, 79, 50, -98, 108 },
    { -104, 22, -56, -42, -70, 1, 72, -68, 121, 96, 63, -100, -36, -111, -32, -12, -74, 106, 38, 43, -46, -15, -43, -88, -74, 41, 92, -28, 77, -26, -74, -46 },
    { 68, -49, 27, -36, 86, -33, 91, 116, 87, 14, -83, 108, 65, 14, -32, 63, 64, 36, -64, 2, 111, 16, 62, 48, -95, -61, 30, -64, 106, -30, -79, 35 },
    { -11, -79, -21, 75, -72, -47, -62, -102, 15, -20, 100, -58, 43, 111, 126, -33, -28, 75, -31, -67, -54, 47, -9, -38, 54, 28, 38, 48, 104, -51, 76, 21 },
    { 44, 109, -64, 93, 15, 16, -84, -44, -103, -77, -30, -37, -1, -122, -99, -56, -108, 31, -11, -5, -57, -49, -44, -96, -44, -5, 44, -102, -58, 76, 20, -75 },
    { 15, 91, 54, -91, -2, -62, -92, 98, -65, 22, 85, -82, 2, 70, -65, 43, -89, 81, 40, -32, -44, 24, -74, -112, -97, 22, -10, -111, 100, -96, -103, 109 },
    { -58, -110, -63, -122, 126, 19, -62, 11, 101, 118, 15, -48, -64, -56, 54, 0, -53, 58, -49, 40, 118, 10, 63, -64, 124, 76, 38, -44, 103, 51, 21, 1 },
    { 77, -60, -62, -92, -42, 113, 52, 101, -115, 124, -109, -29, 36, 56, -9, -55, 45, 11, 43, -20, 123, 105, -56, -5, 106, -66, -33, 69, -101, -104, -111, 2 },
    { -24, 6, -117, 117, 117, 64, -96, -8, -28, 21, -47, -110, 92, 115, 32, 88, -18, 28, 112, -62, 105, -40, -11, -83, 58, -57, 17, 15, 52, -37, -16, -37 },
    { 84, -5, -18, -73, 44, -81, -12, 96, 65, 29, -115, 43, 24, -71, -13, -4, 108, 7, 111, 102, -50, 19, 64, -3, -32, 103, 89, -99, 25, -52, -114, -117 },
    { 15, 60, -9, -95, 62, 7, -102, 65, -106, -74, -62, -55, 124, 13, 10, 53, -75, 84, -94, 94, 58, -70, 50, 40, 8, 31, -39, -53, 13, -127, 43, 29 },
    { 118, -102, -50, -112, 125, -58, -30, 44, 111, -42, -3, -64, -90, -59, 8, -18, 4, 26, 62, 115, -39, 36, 63, -58, -76, 94, -54, 33, -46, 116, -65, 54 },
    { -17, 24, 8, -51, 24, 60, 49, -81, -118, 8, -10, -32, 125, 126, 63, 46, -29, 12, -100, 31, 57, 16, -52, 12, -21, 89, 63, -90, -72, -90, -43, 28 },
    { 126, -82, -20, 122, -52, 33, 35, 76, 105, -53, 78, 73, 106, -84, 1, -73, 120, 74, -21, -92, 46, -45, -48, 123, 28, -63, 44, -97, 7, 105, 72, -84 },
    { 93, -103, 66, -33, -14, -69, -21, -14, 119, 117, 22, 88, -66, -11, 99, 50, -73, -112, -116, 126, -59, 104, -31, 70, 79, -57, 66, -49, -77, 50, 83, -107 },
    { -86, -59, 35, -115, -36, -126, -98, -17, 126, 78, 7, 7, 124, -88, -29, 120, -117, -79, -126, -1, 12, 22, -38, 80, 17, 17, 56, 64, 105, -82, -80, 4 },
    { -48, 124, -30, -111, 108, -65, -66, 112, -126, -60, -126, 100, 116, 17, -118, -127, 108, 72, -20, 9, -70, -12, 83, 106, 100, -103, 85, 70, 81, -108, -109, -37 },
    { -6, -23, 85, 96, 66, -15, -25, -67, -92, 51, -125, -35, -118, -94, 104, 45, -102, 23, -39, -37, 113, -20, 9, -28, -44, 49, -35, -42, 108, -57, -3, -64 },
    { -92, 52, -30, 15, 113, 105, 16, -2, 98, -37, -114, -15, 83, 119, -110, 46, 60, 90, 23, 32, 0, -92, 2, 43, 87, 47, -85, -52, 79, 111, -68, -18 },
};
static const uint8_t w16_dith[4][4] = { { 0, 16, 4, 20 }, { 24, 8, 28, 12 }, { 6, 22, 2, 18 }, { 30, 14, 26, 10 } };
static const uint32_t e16_c8[256] = {      // E16(c8_16(c)): the 256 colours spread out, ready to blend
    0x00000000, 0x0000000A, 0x00000015, 0x0000001F, 0x00800000, 0x0080000A, 0x00800015, 0x0080001F,
    0x01200000, 0x0120000A, 0x01200015, 0x0120001F, 0x01A00000, 0x01A0000A, 0x01A00015, 0x01A0001F,
    0x02400000, 0x0240000A, 0x02400015, 0x0240001F, 0x02C00000, 0x02C0000A, 0x02C00015, 0x02C0001F,
    0x03600000, 0x0360000A, 0x03600015, 0x0360001F, 0x03E00000, 0x03E0000A, 0x03E00015, 0x03E0001F,
    0x00001000, 0x0000100A, 0x00001015, 0x0000101F, 0x00801000, 0x0080100A, 0x00801015, 0x0080101F,
    0x01201000, 0x0120100A, 0x01201015, 0x0120101F, 0x01A01000, 0x01A0100A, 0x01A01015, 0x01A0101F,
    0x02401000, 0x0240100A, 0x02401015, 0x0240101F, 0x02C01000, 0x02C0100A, 0x02C01015, 0x02C0101F,
    0x03601000, 0x0360100A, 0x03601015, 0x0360101F, 0x03E01000, 0x03E0100A, 0x03E01015, 0x03E0101F,
    0x00002400, 0x0000240A, 0x00002415, 0x0000241F, 0x00802400, 0x0080240A, 0x00802415, 0x0080241F,
    0x01202400, 0x0120240A, 0x01202415, 0x0120241F, 0x01A02400, 0x01A0240A, 0x01A02415, 0x01A0241F,
    0x02402400, 0x0240240A, 0x02402415, 0x0240241F, 0x02C02400, 0x02C0240A, 0x02C02415, 0x02C0241F,
    0x03602400, 0x0360240A, 0x03602415, 0x0360241F, 0x03E02400, 0x03E0240A, 0x03E02415, 0x03E0241F,
    0x00003400, 0x0000340A, 0x00003415, 0x0000341F, 0x00803400, 0x0080340A, 0x00803415, 0x0080341F,
    0x01203400, 0x0120340A, 0x01203415, 0x0120341F, 0x01A03400, 0x01A0340A, 0x01A03415, 0x01A0341F,
    0x02403400, 0x0240340A, 0x02403415, 0x0240341F, 0x02C03400, 0x02C0340A, 0x02C03415, 0x02C0341F,
    0x03603400, 0x0360340A, 0x03603415, 0x0360341F, 0x03E03400, 0x03E0340A, 0x03E03415, 0x03E0341F,
    0x00004800, 0x0000480A, 0x00004815, 0x0000481F, 0x00804800, 0x0080480A, 0x00804815, 0x0080481F,
    0x01204800, 0x0120480A, 0x01204815, 0x0120481F, 0x01A04800, 0x01A0480A, 0x01A04815, 0x01A0481F,
    0x02404800, 0x0240480A, 0x02404815, 0x0240481F, 0x02C04800, 0x02C0480A, 0x02C04815, 0x02C0481F,
    0x03604800, 0x0360480A, 0x03604815, 0x0360481F, 0x03E04800, 0x03E0480A, 0x03E04815, 0x03E0481F,
    0x00005800, 0x0000580A, 0x00005815, 0x0000581F, 0x00805800, 0x0080580A, 0x00805815, 0x0080581F,
    0x01205800, 0x0120580A, 0x01205815, 0x0120581F, 0x01A05800, 0x01A0580A, 0x01A05815, 0x01A0581F,
    0x02405800, 0x0240580A, 0x02405815, 0x0240581F, 0x02C05800, 0x02C0580A, 0x02C05815, 0x02C0581F,
    0x03605800, 0x0360580A, 0x03605815, 0x0360581F, 0x03E05800, 0x03E0580A, 0x03E05815, 0x03E0581F,
    0x00006C00, 0x00006C0A, 0x00006C15, 0x00006C1F, 0x00806C00, 0x00806C0A, 0x00806C15, 0x00806C1F,
    0x01206C00, 0x01206C0A, 0x01206C15, 0x01206C1F, 0x01A06C00, 0x01A06C0A, 0x01A06C15, 0x01A06C1F,
    0x02406C00, 0x02406C0A, 0x02406C15, 0x02406C1F, 0x02C06C00, 0x02C06C0A, 0x02C06C15, 0x02C06C1F,
    0x03606C00, 0x03606C0A, 0x03606C15, 0x03606C1F, 0x03E06C00, 0x03E06C0A, 0x03E06C15, 0x03E06C1F,
    0x00007C00, 0x00007C0A, 0x00007C15, 0x00007C1F, 0x00807C00, 0x00807C0A, 0x00807C15, 0x00807C1F,
    0x01207C00, 0x01207C0A, 0x01207C15, 0x01207C1F, 0x01A07C00, 0x01A07C0A, 0x01A07C15, 0x01A07C1F,
    0x02407C00, 0x02407C0A, 0x02407C15, 0x02407C1F, 0x02C07C00, 0x02C07C0A, 0x02C07C15, 0x02C07C1F,
    0x03607C00, 0x03607C0A, 0x03607C15, 0x03607C1F, 0x03E07C00, 0x03E07C0A, 0x03E07C15, 0x03E07C1F,
};
static inline const uint32_t *e16_tab(void) { return c8_pal ? (const uint32_t *)(const void *)(c8_pal + 256) : e16_c8; }
// One span's state, and its dots up to xe (at most 16): built once for each kind of span, so nothing is asked a dot
enum { S16_FLAT, S16_TEX, S16_MAP };
static bool w16_half;                          // the ground's colour once for two dots (WT_DRAW b1)
typedef struct { int us, vs, dus, dvs, f, df, gr, rs, first, last, ya, yb, k, key, wl, hm, wm; float zs, dzs;
                 const uint8_t *tex, *lut, *dith; const uint32_t *e16; uint32_t haze, flat, texels; } s16_t;
static void s16_run(s16_t *s, int xe, const uint16_t *run) {
    fd_run16(s->ya, s->rs, xe, run + s->rs);
    if (s->yb >= 0) fd_run16(s->yb, s->rs, xe, run + s->rs);
    if (s->rs < s->first) s->first = s->rs;
    s->last = xe; s->rs = -1;
}
static inline __attribute__((always_inline)) void s16_dots(const int kind, const bool edge, s16_t *s, int x, int xe, uint16_t *run, uint16_t *zb) {
    int us = s->us, vs = s->vs, f = s->f;
    float zs = s->zs;
    const int dus = s->dus, dvs = s->dvs, df = s->df, gr = s->gr, k = s->k, key = s->key, wl = s->wl, hm = s->hm, wm = s->wm;
    const float dzs = s->dzs;
    const uint8_t *const tex = s->tex, *const lut = s->lut, *const dith = s->dith;
    const uint32_t *const e16 = s->e16;
    const uint32_t haze = s->haze, flat = s->flat;
    const uint16_t *const map = w16_map;
    const bool half = w16_half;
    int px = -9;                                // (half: the dot pe is the colour of)
    uint32_t pe = 0;
    for (; x < xe; x++, us += dus, vs += dvs, zs += dzs, f += df) {
        const unsigned z = (unsigned)(int)zs;
        uint32_t e;
        if (z >= zb[x]) { if (s->rs >= 0) s16_run(s, x - 1, run); continue; }
        const uint32_t d = dith[x & 3];
        const uint32_t fq = (uint32_t)f >> 16;
        if (kind == S16_MAP && (x & 1) && px == x - 1) e = pe;
        else if (kind == S16_MAP) {
            int gn = 0, um = us, vm = vs;
            if (gr) {                       // the detail; it also moves the place in the map, so an edge there is ragged, not a smear
                const int gu = us >> 9 & 31, gv = vs >> 9 & 31, g3 = gu * gv >> 5, a0 = us >> 14 & 31, a1 = (a0 + 1) & 31;
                const int8_t *const n0 = w16_grain[vs >> 14 & 31], *const n1 = w16_grain[((vs >> 14) + 1) & 31];
                gn = (n0[a0] * (32 - gu - gv + g3) + n0[a1] * (gu - g3) + n1[a0] * (gv - g3) + n1[a1] * g3) * gr;
                um += gn >> 2; vm -= gn >> 2;
            }
            const uint32_t fu = (uint32_t)um >> 11 & 31, fv = (uint32_t)vm >> 11 & 31, u = (uint32_t)um >> 16 & 63, v = (uint32_t)vm >> 16 & 63;
            const uint32_t u1 = (u + 1) & 63, w3 = fu * fv >> 5;
            const uint16_t *const a = map + v * 64, *const b = map + ((v + 1) & 63) * 64;
            e = E16(a[u]) * (32 - fu - fv + w3) + E16(a[u1]) * (fu - w3) + E16(b[u]) * (fv - w3) + E16(b[u1]) * w3;
            if (edge) {
                const int da = us > w16_eu ? us - w16_eu : w16_eu - us, db = vs > w16_ev ? vs - w16_ev : w16_ev - vs;
                int o = ((da > db ? da : db) - (20 << 16)) >> 14;
                if (o > 0) {
                    if (o > 32) o = 32;
                    const uint32_t p = (uint32_t)((um >> 1) + w16_ku), r = (uint32_t)((vm >> 1) + w16_kv);
                    const uint32_t gu = p >> 11 & 31, gv = r >> 11 & 31, p0 = p >> 16 & 63, p1 = (p0 + 1) & 63, g3 = gu * gv >> 5;
                    const uint16_t *const m = w16_map2 + (r >> 16 & 63) * 64, *const n = w16_map2 + (((r >> 16) + 1) & 63) * 64;
                    const uint32_t e2 = E16(m[p0]) * (32 - gu - gv + g3) + E16(m[p1]) * (gu - g3) + E16(n[p0]) * (gv - g3) + E16(n[p1]) * g3;
                    e = (e >> 5 & E16_MASK) * (uint32_t)(32 - o) + (e2 >> 5 & E16_MASK) * (uint32_t)o;
                }
            }
            // brighter and darker: a lot on land, a little on water (more blue than red)
            if (gn) {                       // (a part of the way to black or to a light colour: no field can run over)
                const int g = (e & 0x3FFu) > (e >> 21 & 0x3FFu) ? gn >> 16 : gn >> 15;
                e = (e >> 5 & E16_MASK) * (uint32_t)(32 - (g < 0 ? -g : g)) + (g > 0 ? (uint32_t)g * W16_LIGHT : 0);
            }
            if (half) { px = x; pe = e; }
            s->texels++;
        } else if (kind == S16_TEX) {
            const unsigned col = tex[(((vs >> 16) & hm) << wl) | ((us >> 16) & wm)];
            if ((int)col == key) { if (s->rs >= 0) s16_run(s, x - 1, run); continue; }
            e = e16[lut ? lut[col] : col];
            if (k != 32) e = (e * (uint32_t)k + (fq ? 0 : d * E16_1)) >> 5 & E16_MASK;
            s->texels++;
        } else e = flat;
        if (kind == S16_MAP) e = (fq ? e : e + d * E16_1) >> 5 & E16_MASK;
        if (fq) e = (e * (32 - fq) + haze * fq + d * E16_1) >> 5 & E16_MASK;
        zb[x] = (uint16_t)z;
        run[x] = (uint16_t)(e | e >> 16);
        if (s->rs < 0) s->rs = x;
    }
}
static void UB_NEAR(0, w_span16)(int y, int x0, int x1, float ic, float uc, float vc, float di, float du, float dv,
                                               const uint8_t *tex, int wl, int hm, int wm, const uint8_t *lut, unsigned colour) {
    uint16_t *const run = (uint16_t *)(void *)span_run - x0;
    uint16_t *const zb = zc - zc_lo;
    const uint32_t *const e16 = e16_tab();
    const int key = tp_key, k = w16_k;
    const uint16_t *const map = tex ? 0 : w16_map;
    const uint8_t *const dith = w16_dith[y & 3];
    const bool fog = wsf_ftab != 0, edge = map && w16_map2;
    const uint32_t haze = e16[wcam.haze & 255], flat = e16[colour & 255] * (uint32_t)k >> 5 & E16_MASK;
    const float fk = wsf_k * (32.f * 65536.f / 7.999f), f0 = wsf_f0;
    const int ya = pg_cur >= 0 ? y + PAGE_LINES * pg_cur : y;
    const int yb = pg_cur < 0 && pg_double ? y + PAGE_LINES : -1;
    s16_t s = { .rs = -1, .first = 1 << 30, .last = -1, .ya = ya, .yb = yb, .k = k, .key = key, .wl = wl, .hm = hm, .wm = wm,
                .tex = tex, .lut = lut, .dith = dith, .e16 = e16, .haze = haze, .flat = flat };
    float ica = ic > 1e-9f ? ic : 1e-9f;
    float wa = 1.0f / ica, za = 65535.0f / (1.0f + 16.0f * ica);
    if (za > 65534.0f) za = 65534.0f;
    int fa = 0;
#define W_FOG(w) ({ const float q = ((w) * 8.0f - f0) * fk; q <= 0.f ? 0 : q >= 2097152.f ? 2097152 : (int)q; })
    if (fog) fa = W_FOG(wa);
    for (int x = x0; x <= x1; ) {
        const int n = x1 - x + 1 < 16 ? x1 - x + 1 : 16;
        const float ic2 = ic + di * n, uc2 = uc + du * n, vc2 = vc + dv * n;
        const float icb = ic2 > 1e-9f ? ic2 : 1e-9f;
        const float wb = 1.0f / icb;
        float zb2 = 65535.0f / (1.0f + 16.0f * icb);
        if (zb2 > 65534.0f) zb2 = 65534.0f;
        const float rn = n == 16 ? 0.0625f : 1.0f / n;
        const float dzs = (zb2 - za) * rn;
        const int xe = x + n;
        int f = fa, df = 0, fb = 0;             // the haze, 0-32 x 65536
        if (fog) { fb = W_FOG(wb); df = (fb - fa) / n; }
        int gr = 0;                             // how strong the detail is here, 0-64
        if (map) { const float q = 1.5f - wa * wa * w16_far * .5f; gr = q <= 0.f ? 0 : q >= 1.f ? 64 : (int)(q * 64.f); }
        const float ua = uc * wa, va = vc * wa;
        int us = (int)((ua + 256.f) * 65536.f), vs = (int)((va + 256.f) * 65536.f);     // (+256: never below 0)
        const int dus = (int)((uc2 * wb - ua) * rn * 65536.f), dvs = (int)((vc2 * wb - va) * rn * 65536.f);
        s.us = us; s.vs = vs; s.dus = dus; s.dvs = dvs; s.f = f; s.df = df; s.gr = gr; s.zs = za; s.dzs = dzs;
        if (map) {
            // (the ring's edge: near it at one end at least, or nowhere between)
            bool eg = false;
            if (edge) for (int i = 0; i < 2; i++) {
                const int du1 = us + dus * (i ? n - 1 : 0) - w16_eu, dv1 = vs + dvs * (i ? n - 1 : 0) - w16_ev;
                eg |= du1 > 20 << 16 || du1 < -(20 << 16) || dv1 > 20 << 16 || dv1 < -(20 << 16);
            }
            if (eg) s16_dots(S16_MAP, true, &s, x, xe, run, zb); else s16_dots(S16_MAP, false, &s, x, xe, run, zb);
        } else if (tex) s16_dots(S16_TEX, false, &s, x, xe, run, zb);
        else s16_dots(S16_FLAT, false, &s, x, xe, run, zb);
        x = xe;
        ic = ic2; uc = uc2; vc = vc2; wa = wb; za = zb2; fa = fb;
    }
    if (s.rs >= 0) s16_run(&s, x1, run);
#undef W_FOG
    copro_work.texels += s.texels;
    if (s.last >= 0) {
        if (s.first - zc_lo < zc_d0) zc_d0 = s.first - zc_lo;
        if (s.last - zc_lo > zc_d1) zc_d1 = s.last - zc_lo;
    }
    zc_store();
}

// One triangle into the V9990 image (the viewport; the page as pix() picks it): slot's
// texture (lut: each texel's dot value through it, or none), or colour when slot < 0.
// Dots whose centres are inside (top-left rule), so triangles sharing an edge meet exactly.
static void UB_3D(tri_persp)(pvtx_t p0, pvtx_t p1, pvtx_t p2, int slot, bool ztest, const uint8_t *lut, unsigned colour) {
    pvtx_t t;
    if (p1.y < p0.y) { t = p0; p0 = p1; p1 = t; }
    if (p2.y < p0.y) { t = p0; p0 = p2; p2 = t; }
    if (p2.y < p1.y) { t = p1; p1 = p2; p2 = t; }
    if (p2.y - p0.y < 1e-6f) return;
    if (tp_sub) {                               // (the 3D world: most far triangles have no row)
        int ya = (int)ceilf(p0.y - 0.5f), yb = (int)ceilf(p2.y - 0.5f) - 1;
        if (ya < vpy0) ya = vpy0;
        if (yb > vpy0 + vph - 1) yb = vpy0 + vph - 1;
        if (ya > yb) return;
    }
    const int ml = tp_sub ? tp_mip : 0;
    const uint8_t *tex = slot >= 0 ? (ml ? texs_mip(slot, ml) : texs_fast(slot)) : 0;
    if (slot >= 0 && (!tex || texs_wl[slot] == 255)) return;
    const int wl = tex ? texs_wl[slot] - ml : 0, hl = tex ? texs_hl[slot] - ml : 0;
    const int wm = (1 << wl) - 1, hm = (1 << hl) - 1;
    // per corner: 1/w, u/w, v/w (straight across the screen)
    const pvtx_t *c[3] = { &p0, &p1, &p2 };
    float iw[3], uw[3], vw[3];
    for (int i = 0; i < 3; i++) {
        const float w = c[i]->w > 1e-4f ? c[i]->w : 1e-4f;
        iw[i] = 1.0f / w; uw[i] = c[i]->u * iw[i]; vw[i] = c[i]->v * iw[i];
    }
    int y0 = (int)ceilf(p0.y - 0.5f), y1 = (int)ceilf(p2.y - 0.5f) - 1;
    if (y0 < vpy0) y0 = vpy0;
    if (y1 > vpy0 + vph - 1) y1 = vpy0 + vph - 1;
    if (y1 >= imgh) y1 = imgh - 1;
    if (y0 < 0) y0 = 0;
    const float dyl = p2.y - p0.y;
    const float dy01 = p1.y - p0.y, dy12 = p2.y - p1.y;
    const float idyl = 1.0f / dyl, idy01 = dy01 > 1e-6f ? 1.0f / dy01 : 0.0f, idy12 = dy12 > 1e-6f ? 1.0f / dy12 : 0.0f;
    const bool rcp = tp_sub;                    // (the 3D world: a multiply, not a divide)
    for (int y = y0; y <= y1; y++) {
        const float yc = (float)y + 0.5f;
        // the long edge 0-2, and the short one (0-1 above corner 1, 1-2 below)
        const float ta = rcp ? (yc - p0.y) * idyl : (yc - p0.y) / dyl;
        float xa = p0.x + (p2.x - p0.x) * ta;
        float ia = iw[0] + (iw[2] - iw[0]) * ta, ua = uw[0] + (uw[2] - uw[0]) * ta, va = vw[0] + (vw[2] - vw[0]) * ta;
        float xb, ib, ub, vb;
        if (yc < p1.y) {
            const float dy = dy01, tb = dy > 1e-6f ? (rcp ? (yc - p0.y) * idy01 : (yc - p0.y) / dy) : 1.0f;
            xb = p0.x + (p1.x - p0.x) * tb;
            ib = iw[0] + (iw[1] - iw[0]) * tb; ub = uw[0] + (uw[1] - uw[0]) * tb; vb = vw[0] + (vw[1] - vw[0]) * tb;
        } else {
            const float dy = dy12, tb = dy > 1e-6f ? (rcp ? (yc - p1.y) * idy12 : (yc - p1.y) / dy) : 0.0f;
            xb = p1.x + (p2.x - p1.x) * tb;
            ib = iw[1] + (iw[2] - iw[1]) * tb; ub = uw[1] + (uw[2] - uw[1]) * tb; vb = vw[1] + (vw[2] - vw[1]) * tb;
        }
        if (xb < xa) {
            float s = xa; xa = xb; xb = s; s = ia; ia = ib; ib = s; s = ua; ua = ub; ub = s; s = va; va = vb; vb = s;
        }
        const float span = xb - xa;
        if (span < 1e-6f) continue;
        int x0 = (int)ceilf(xa - 0.5f), x1 = (int)ceilf(xb - 0.5f) - 1;
        if (x0 < vpx0) x0 = vpx0;
        if (x0 < 0) x0 = 0;
        if (x1 > vpx0 + vpw - 1) x1 = vpx0 + vpw - 1;
        if (x1 >= imgw) x1 = imgw - 1;
        if (x0 > x1) continue;
        float di, du, dv;
        if (rcp) { const float rs = 1.0f / span; di = (ib - ia) * rs; du = (ub - ua) * rs; dv = (vb - va) * rs; }
        else { di = (ib - ia) / span; du = (ub - ua) / span; dv = (vb - va) / span; }
        const float f0 = (float)x0 + 0.5f - xa;
        float ic = ia + di * f0, uc = ua + du * f0, vc = va + dv * f0;
        if (!ztest && fd_vram && fd_bpp == 8 && x1 - x0 < 1024) {   // the span built in SRAM, then written
            uint8_t *const run = span_run;
            for (int x = x0; x <= x1; x++, ic += di, uc += du, vc += dv) {
                const float w = 1.0f / (ic > 1e-9f ? ic : 1e-9f);
                unsigned col = colour;
                if (tex) {
                    const int u = (int)floorf(uc * w), v = (int)floorf(vc * w);
                    col = tex[((v & hm) << wl) | (u & wm)];
                    copro_work.texels++;
                    if (lut) col = lut[col];
                }
                run[x - x0] = (uint8_t)col;
            }
            if (pg_cur >= 0) fd_run8(y + PAGE_LINES * pg_cur, x0, x1, run);
            else { fd_run8(y, x0, x1, run); if (pg_double) fd_run8(y + PAGE_LINES, x0, x1, run); }
            continue;
        }
        if (tp_sub && ztest && fd_vram && fd_bpp == 16 && x1 - x0 < 512 && zc_load(y, x0, x1 + 1)) {
            w_span16(y, x0, x1, ic, uc, vc, di, du, dv, tex, wl, hm, wm, lut, colour);
            continue;
        }
        if (tp_sub && ztest && fd_vram && fd_bpp == 8 && x1 - x0 < 1024 && zc_load(y, x0, x1 + 1)) {
            w_span(y, x0, x1, ic, uc, vc, di, du, dv, tex, wl, hm, wm, lut, colour);
            continue;
        }
        if (ztest && fd_vram && fd_bpp == 8 && x1 - x0 < 1024 && zc_load(y, x0, x1 + 1)) {
            // Z-tested, the span's Z values in SRAM (zc_*): the same tests in the same order as
            // pix_z, the dots that pass written as runs
            uint8_t *const run = span_run;
            int rs = -1;                            // the run being built: from x rs
            for (int x = x0; x <= x1; x++, ic += di, uc += du, vc += dv) {
                const float w = 1.0f / (ic > 1e-9f ? ic : 1e-9f);
                const float zf = 65535.0f * w / (w + 16.0f);
                if (!zc_test(x, (uint16_t)(zf > 65534.0f ? 65534.0f : zf))) {
                    if (rs >= 0) {
                        if (pg_cur >= 0) fd_run8(y + PAGE_LINES * pg_cur, rs, x - 1, run + (rs - x0));
                        else { fd_run8(y, rs, x - 1, run + (rs - x0)); if (pg_double) fd_run8(y + PAGE_LINES, rs, x - 1, run + (rs - x0)); }
                        rs = -1;
                    }
                    continue;
                }
                unsigned col = colour;
                if (tex) {
                    const int u = (int)floorf(uc * w), v = (int)floorf(vc * w);
                    col = tex[((v & hm) << wl) | (u & wm)];
                    copro_work.texels++;
                    if (lut) col = lut[col];
                }
                run[x - x0] = (uint8_t)col;
                if (rs < 0) rs = x;
            }
            if (rs >= 0) {
                if (pg_cur >= 0) fd_run8(y + PAGE_LINES * pg_cur, rs, x1, run + (rs - x0));
                else { fd_run8(y, rs, x1, run + (rs - x0)); if (pg_double) fd_run8(y + PAGE_LINES, rs, x1, run + (rs - x0)); }
            }
            zc_store();
            continue;
        }
        if (!ztest && !fd_vram) v9990_lock();
        for (int x = x0; x <= x1; x++, ic += di, uc += du, vc += dv) {
            const float w = 1.0f / (ic > 1e-9f ? ic : 1e-9f);
            unsigned col = colour;
            if (tex) {
                const int u = (int)floorf(uc * w), v = (int)floorf(vc * w);
                col = tex[((v & hm) << wl) | (u & wm)];
                copro_work.texels++;
                if (lut) col = lut[col];
            }
            if (ztest) {
                const float z = 65535.0f * w / (w + 16.0f);
                pix_z(x, y, (uint16_t)(z > 65534.0f ? 65534.0f : z), col);
            } else if (pg_cur >= 0) wput(x, y + PAGE_LINES * pg_cur, col);
            else { wput(x, y, col); if (pg_double) wput(x, y + PAGE_LINES, col); }
        }
        if (!ztest && !fd_vram) v9990_unlock();
    }
}

#define MODEL_MAX  16
#define MODEL_VMAX 64
#define MODEL_EMAX 128
#define MODEL_MEM  0x4C0000u                    // card memory: model n at n * 2K
// per slot p (0, 1: the V9990's pages; 2: the CPC canvas, so a model can be on both screens):
// MD_DRAWN + 2p, MD_TARGET + 2p, the last drawing's points at MD_LAST + 256p
enum { MD_NV = 0, MD_NE = 1, MD_DRAWN = 2, MD_TARGET = 3, MD_NF = 8, MD_SHADE = 9, MD_TEX = 10, MD_VERTS = 16,
       MD_EDGES = 208, MD_LAST = 464, MD_SLOTS = 3, MD_FACES = 1232 };   // faces: 6 bytes each
#define MODEL_FMAX 64
static void model_forget(uint8_t *m) { for (int q = 0; q < MD_SLOTS; q++) m[MD_DRAWN + 2 * q] = 0; }
static uint8_t *model_mem(int id) {
    return id >= 0 && id < MODEL_MAX ? mem_ptr(MODEL_MEM + (uint32_t)id * 2048u) : 0;
}
static void model_reset(void) {
    for (int i = 0; i < MODEL_MAX; i++) { uint8_t *m = model_mem(i); if (m) { m[MD_NV] = 0; m[MD_NF] = 0; m[MD_TEX] = 255; model_forget(m); } }
}
static void tline(int target, int x0, int y0, int x1, int y1, unsigned c) {
    if (target == 0) line2d(x0, y0, x1, y1, c);
    else cpc_line(target - 1, x0, y0, x1, y1, (uint8_t)c);
}
// a span x0..x1 (both drawn) on a target; the V9990's in one lock
static void tspan(int target, int y, int x0, int x1, unsigned c) {
    if (x0 > x1) { const int t = x0; x0 = x1; x1 = t; }
    if (x0 < -1) x0 = -1;
    if (x1 > 1024) x1 = 1024;
    if (target != 0) {
        if (fd_slow()) for (int x = x0; x <= x1; x++) cpc_plot(target - 1, x, y, (uint8_t)c);
        else cpc_hspan(target - 1, y, x0, x1, (uint8_t)c);
        return;
    }
    if (y < vpy0 || y >= vpy0 + vph || y < 0 || y >= imgh) return;
    const int lo = x0 > vpx0 ? x0 : vpx0, hi = x1 < vpx0 + vpw - 1 ? x1 : vpx0 + vpw - 1;
    if (lo > hi) return;
    if (fd_vram) {
        const int h = hi < imgw ? hi : imgw - 1;
        if (pg_cur >= 0) fd_span(y + PAGE_LINES * pg_cur, lo, h, c);
        else { fd_span(y, lo, h, c); if (pg_double) fd_span(y + PAGE_LINES, lo, h, c); }
        return;
    }
    v9990_lock();
    for (int x = lo; x <= hi && x < imgw; x++) {
        if (pg_cur >= 0) wput(x, y + PAGE_LINES * pg_cur, c);
        else { wput(x, y, c); if (pg_double) wput(x, y + PAGE_LINES, c); }
    }
    v9990_unlock();
}
// a convex polygon (n <= 4 points), filled with its edges: two faces sharing an edge both
// draw it, so no gap shows between them
static void poly_fill(int target, const int *px, const int *py, int n, unsigned c) {
    int ymin = py[0], ymax = py[0];
    for (int i = 1; i < n; i++) { if (py[i] < ymin) ymin = py[i]; if (py[i] > ymax) ymax = py[i]; }
    const int ylim = target == 0 ? imgh : 200;
    if (ymin < 0) ymin = 0;
    if (ymax >= ylim) ymax = ylim - 1;
    for (int y = ymin; y <= ymax; y++) {
        int xl = 1 << 30, xr = -(1 << 30);
        for (int i = 0; i < n; i++) {
            const int j = i + 1 < n ? i + 1 : 0;
            const int x0 = px[i], y0 = py[i], x1 = px[j], y1 = py[j];
            if (y < (y0 < y1 ? y0 : y1) || y > (y0 < y1 ? y1 : y0)) continue;
            int xa, xb;
            if (y0 == y1) { xa = x0; xb = x1; }
            else xa = xb = x0 + (int)lroundf((float)(y - y0) * (float)(x1 - x0) / (float)(y1 - y0));
            if (xa > xb) { const int t = xa; xa = xb; xb = t; }
            if (xa < xl) xl = xa;
            if (xb > xr) xr = xb;
        }
        if (xl <= xr) tspan(target, y, xl, xr, c);
    }
}
static int rd16s(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }
// face f's points in slot `page`'s last drawing; its area x 2, > 0 when it faces the viewer
static int face_pts(const uint8_t *m, int page, int f, int *px, int *py) {
    const uint8_t *fc = m + MD_FACES + 6 * f, *pt = m + MD_LAST + 256 * page;
    const int n = fc[3] == 255 ? 3 : 4, nv = m[MD_NV];
    for (int i = 0; i < n; i++) {
        const int v = fc[i] < nv ? fc[i] : 0;
        px[i] = rd16s(pt + 4 * v); py[i] = rd16s(pt + 4 * v + 2);
    }
    return n;
}
static long face_area(const int *px, const int *py, int n) {
    long a = 0;
    for (int i = 0; i < n; i++) { const int j = i + 1 < n ? i + 1 : 0; a += (long)px[i] * py[j] - (long)px[j] * py[i]; }
    return a;
}
// the model's last drawing in slot `page`, in colour c: its edges, or (solid) the faces that
// faced the viewer -- how a drawing is taken away
static void model_lines(const uint8_t *m, int page, unsigned c) {
    const int nv = m[MD_NV], ne = m[MD_NE], target = m[MD_TARGET + 2 * page];
    const uint8_t *pt = m + MD_LAST + 256 * page;
    pg_cur = target == 0 ? page : -1;
    if (m[MD_NF]) {
        for (int f = 0; f < m[MD_NF]; f++) {
            int px[4], py[4];
            const int n = face_pts(m, page, f, px, py);
            if (face_area(px, py, n) <= 0) continue;
            if (target == 0 && m[MD_TEX] < TEXS_MAX && texs_wl[m[MD_TEX]] != 255) {   // textured: the same dots its triangles drew
                pvtx_t q[4];
                for (int i = 0; i < n; i++) { q[i].x = (float)px[i]; q[i].y = (float)py[i]; q[i].w = 1.f; q[i].u = q[i].v = 0.f; }
                tri_persp(q[0], q[1], q[2], -1, false, 0, c);
                if (n == 4) tri_persp(q[0], q[2], q[3], -1, false, 0, c);
            } else poly_fill(target, px, py, n, c);
        }
    } else
        for (int e = 0; e < ne; e++) {
            const int a = m[MD_EDGES + 2 * e], b = m[MD_EDGES + 2 * e + 1];
            if (a >= nv || b >= nv) continue;
            tline(target, rd16s(pt + 4 * a), rd16s(pt + 4 * a + 2), rd16s(pt + 4 * b), rd16s(pt + 4 * b + 2), c);
        }
    pg_cur = -1;
}
// a BD8 colour (G3 R3 B2) at brightness k (0-1)
static unsigned shade_bd8(unsigned c, float k) {
    const int g = (int)lroundf(((c >> 5) & 7) * k), r = (int)lroundf(((c >> 2) & 7) * k), b = (int)lroundf((c & 3) * k);
    return (unsigned)(g << 5 | r << 2 | b);
}
static int clamp16(float v) { return v < -16000.f ? -16000 : v > 16000.f ? 16000 : (int)lroundf(v); }
static void model_draw(int id, int target, uint8_t ax, uint8_t ay, uint8_t az, int cx, int cy,
                       int size, unsigned colour, int fl, unsigned bg) {
    uint8_t *m = model_mem(id);
    if (!m || !m[MD_NV]) return;
    // the slot drawn: the V9990's page being drawn (see obj_draw_all), or the canvas's
    const int p = target != 0 ? 2 : pg_double ? pg_draw : 0;
    // take away: b0 this slot's last drawing; b2 alone every slot's on this screen (take away
    // only); b2+b0 this slot's only (take away only)
    for (int q = 0; q < MD_SLOTS; q++)
        if (((fl & 1) ? q == p : (fl & 4) && (q == 2) == (p == 2)) && m[MD_DRAWN + 2 * q]) { model_lines(m, q, bg); m[MD_DRAWN + 2 * q] = 0; }
    if (fl & 4) return;
    const float sx = sin_table[ax] / 255.f, cxr = sin_table[(ax + 64) & 0xFF] / 255.f;
    const float sy = sin_table[ay] / 255.f, cyr = sin_table[(ay + 64) & 0xFF] / 255.f;
    const float sz = sin_table[az] / 255.f, czr = sin_table[(az + 64) & 0xFF] / 255.f;
    const float xs = (float)target_aspect(target), sc = size / 128.f;
    static UB_3D_DATA float rx[MODEL_VMAX], ry[MODEL_VMAX], rz[MODEL_VMAX], wv[MODEL_VMAX];   // static: core 0 only, and its stack is small
    for (int v = 0; v < m[MD_NV]; v++) {
        const float x0 = (int8_t)m[MD_VERTS + 3 * v], y0 = (int8_t)m[MD_VERTS + 3 * v + 1];
        const float z0 = (int8_t)m[MD_VERTS + 3 * v + 2];
        const float y1 = y0 * cxr - z0 * sx, z1 = y0 * sx + z0 * cxr;       // about x
        const float x2 = x0 * cyr + z1 * sy, z2 = z1 * cyr - x0 * sy;       // about y
        const float x3 = x2 * czr - y1 * sz, y3 = x2 * sz + y1 * czr;       // about z
        rx[v] = x3; ry[v] = y3; rz[v] = z2;
        float k = 1.f;
        wv[v] = 1.f;
        if (!(fl & 2)) { const float d = 384.f + z2; k = d > 8.f ? 384.f / d : 48.f; wv[v] = d > 8.f ? d : 8.f; }
        const int px = clamp16(cx + x3 * k * sc * xs), py = clamp16(cy + y3 * k * sc);
        uint8_t *pt = m + MD_LAST + 256 * p + 4 * v;
        pt[0] = (uint8_t)px; pt[1] = (uint8_t)(px >> 8); pt[2] = (uint8_t)py; pt[3] = (uint8_t)(py >> 8);
    }
    m[MD_TARGET + 2 * p] = (uint8_t)target;
    if (!m[MD_NF]) { model_lines(m, p, colour); m[MD_DRAWN + 2 * p] = 1; return; }
    // solid: the faces that face the viewer, the farthest first, each in its own colour
    static UB_3D_DATA int order[MODEL_FMAX];
    int n = 0;
    static UB_3D_DATA float depth[MODEL_FMAX];
    for (int f = 0; f < m[MD_NF]; f++) {
        int px[4], py[4];
        const int k = face_pts(m, p, f, px, py);
        if (face_area(px, py, k) <= 0) continue;
        const uint8_t *fc = m + MD_FACES + 6 * f;
        float z = 0;
        for (int i = 0; i < k; i++) z += rz[fc[i] < m[MD_NV] ? fc[i] : 0];
        depth[f] = z / k;
        int i = n++;
        while (i > 0 && depth[order[i - 1]] < depth[f]) { order[i] = order[i - 1]; i--; }
        order[i] = f;
    }
    pg_cur = target == 0 ? p : -1;
    for (int i = 0; i < n; i++) {
        const int f = order[i];
        const uint8_t *fc = m + MD_FACES + 6 * f;
        int px[4], py[4];
        const int k = face_pts(m, p, f, px, py);
        unsigned c = target == 0 ? fc[4] : fc[5];
        float lit_k = 1.f;
        if (target == 0 && m[MD_SHADE]) {         // lit from the front, up and to the left
            const int a = fc[0] % MODEL_VMAX, b = fc[1] % MODEL_VMAX, d = fc[2] % MODEL_VMAX;
            const float ux = rx[b] - rx[a], uy = ry[b] - ry[a], uz = rz[b] - rz[a];
            const float vx = rx[d] - rx[a], vy = ry[d] - ry[a], vz = rz[d] - rz[a];
            float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            if (nz > 0) { nx = -nx; ny = -ny; nz = -nz; }   // towards the viewer (it is shown)
            const float len = sqrtf(nx * nx + ny * ny + nz * nz);
            float lit = 0.f;
            if (len > 0) { lit = (nx * -0.40f + ny * -0.50f + nz * -0.77f) / len; if (lit < 0) lit = 0; }
            lit_k = 0.3f + 0.7f * lit;
            c = shade_bd8(c, lit_k);
        }
        const int slot = m[MD_TEX];
        if (target == 0 && slot < TEXS_MAX && texs_wl[slot] != 255) {   // textured, perspective correct
            const uint8_t *uv = mem_ptr(MODEL_UV_MEM + (uint32_t)id * 512u + 8u * (uint32_t)f);
            static UB_3D_DATA uint8_t lut[256];
            const uint8_t *lp = 0;
            if (m[MD_SHADE]) { for (int i = 0; i < 256; i++) lut[i] = (uint8_t)shade_bd8((unsigned)i, lit_k); lp = lut; }
            pvtx_t q[4];
            for (int i = 0; i < k; i++) {
                const int vi = fc[i] < m[MD_NV] ? fc[i] : 0;
                q[i].x = (float)px[i]; q[i].y = (float)py[i]; q[i].w = wv[vi];   // the points kept: taken away exactly
                q[i].u = uv ? uv[2 * i] : 0; q[i].v = uv ? uv[2 * i + 1] : 0;
            }
            tri_persp(q[0], q[1], q[2], slot, false, lp, 0);
            if (k == 4) tri_persp(q[0], q[2], q[3], slot, false, lp, 0);
            continue;
        }
        poly_fill(target, px, py, k, c);
    }
    pg_cur = -1;
    m[MD_DRAWN + 2 * p] = 1;
}

// ---------------------------------------------------------------- the 3D world (W_*)
// A world of up to WV_MAX vertices (x y z, 16-bit world units, z up) and WF_MAX faces (quads or
// triangles: a colour, or a texture slot and a texel rectangle), kept in card memory. W_DRAW
// draws faces through the camera W_CAMERA set: turned, clipped at the near plane, projected,
// back faces left out, lit by the sun, hazed with distance, Z-tested into the page being drawn.
// W_MODEL puts a solid model (MODEL_DEF / MODEL_FACES / MODEL_UV: x forward, y left, z up,
// faces anticlockwise seen from outside) into the same world; W_SKY fills the picture with a
// sky and a ground graded by angle above and below the horizon. The Z-buffer and the textures
// take the depth in eighths of a unit (16 = 128 units: half the Z range).
#define WV_MEM  0x600000u                       // card memory: vertices, 6 bytes each
#define WV_MAX  8192u
#define WF_MEM  0x610000u                       // faces, WF_SIZE bytes each
#define WF_MAX  4096u
#define WF_SIZE 15u                             // a b c d (2 each, d 65535: a triangle) colour slot flags u0 v0 u1 v1
#define W_SCRATCH 0x620000u                     // card memory: W_SKY's colours, W_MODELS' colour sets
                                                // (SRAM is short: the heap needs what is left)
enum { WF_SHADE = 1, WF_FOG = 2, WF_TWO = 4 };
static const float w_sun[3] = { -0.4506f, 0.3505f, 0.8211f };   // towards the sun (length 1)
static float tp_far = 1.0f;                     // w_poly's depths x this (copro_terrain.inc)
typedef struct { float x, y, z, u, v; } wv_t;   // a corner in camera space, texels u v
// SRAM work area for W_DRAW and W_MODEL (never both at once). W_DRAW: faces read 16 at a time
// (one run of words, not a PSRAM transfer a byte) and a window of 256 vertices read in one run,
// each turned to camera space the first time a face uses it, not once a face. W_MODEL: the
// model's turned vertices (the faces' corners read from here, not PSRAM).
#define WVW_N 256                               // the vertex window
#define WFC_N 16                                // faces read at a time
static union {
    struct {
        int16_t raw[WVW_N][3];                  // the window's vertices as stored
        float cam[WVW_N][3];                    // turned (once wvw_done says so)
        uint32_t done[WVW_N / 32];
        uint8_t faces[WFC_N * 15];
    } d;
    struct { float wpv[64][3]; wv_t cvv[64]; } m;
} w_work UB_3D_DATA __attribute__((aligned(4)));

static unsigned UB_NEAR(4, mix_bd8)(unsigned c, unsigned h, float f) {   // c towards h by f (0-1)
    const int g = (int)((c >> 5) & 7), r = (int)((c >> 2) & 7), b = (int)(c & 3);
    const int hg = (int)((h >> 5) & 7), hr = (int)((h >> 2) & 7), hb = (int)(h & 3);
    return (unsigned)((int)lroundf(g + (hg - g) * f) << 5 | (int)lroundf(r + (hr - r) * f) << 2 | (int)lroundf(b + (hb - b) * f));
}
// a texture's dots lit by k and hazed by f, kept for the next faces alike (2 kept)
static const uint8_t *UB_NEAR(2, w_lut)(float k, float f) {
    static uint8_t lut[2][256];
    static int key[2] = { -1, -1 }, next;
    const int kq = (int)lroundf(k * 15.f), fq = (int)lroundf(f * 7.f), kk = kq << 4 | fq;
    for (int i = 0; i < 2; i++) if (key[i] == kk) return lut[i];
    const int i = next; next ^= 1;
    key[i] = kk;
    // each channel's levels lit and hazed (as shade_bd8 then mix_bd8 would), then the 256 colours
    // from those: a few us, not the 1536 roundings of the colours one by one
    const unsigned h = wcam.haze;
    const int hg = (int)((h >> 5) & 7), hr = (int)((h >> 2) & 7), hb = (int)(h & 3);
    uint8_t G[8], R[8], B[4];
    for (int v = 0; v < 8; v++) {
        const int s8 = (v * kq * 2 + 15) / 30;  // round(v * kq / 15)
        G[v] = (uint8_t)(s8 + ((hg - s8) * fq * 2 + (hg >= s8 ? 7 : -7)) / 14);
        R[v] = (uint8_t)(s8 + ((hr - s8) * fq * 2 + (hr >= s8 ? 7 : -7)) / 14);
        if (v < 4) B[v] = (uint8_t)(s8 + ((hb - s8) * fq * 2 + (hb >= s8 ? 7 : -7)) / 14);
    }
    for (int c = 0; c < 256; c++) lut[i][c] = (uint8_t)(G[c >> 5] << 5 | R[(c >> 2) & 7] << 2 | B[c & 3]);
    return lut[i];
}
static inline void w_view(float x, float y, float z, wv_t *o) {   // world -> camera
    const float dx = x - wcam.ex, dy = y - wcam.ey, dz = z - wcam.ez;
    o->x = dx * wcam.r[0] + dy * wcam.r[1] + dz * wcam.r[2];
    o->y = dx * wcam.u[0] + dy * wcam.u[1] + dz * wcam.u[2];
    o->z = dx * wcam.f[0] + dy * wcam.f[1] + dz * wcam.f[2];
}
// a polygon of n corners (camera space): clipped at the near plane, projected, drawn as a fan
static void UB_NEAR(1, w_poly)(const wv_t *in, int n, int slot, const uint8_t *lut, unsigned colour) {
    wv_t cc[8];
    const wv_t *c = cc;
    int m = 0;
    const float nz = wcam.near_;
    bool all = true;
    for (int i = 0; i < n; i++) if (in[i].z < nz) { all = false; break; }
    if (all) { c = in; m = n; }                 // (all in front: nothing to clip)
    else for (int i = 0; i < n; i++) {
        const wv_t *a = &in[i], *b = &in[(i + 1) % n];
        const bool ai = a->z >= nz, bi = b->z >= nz;
        if (ai) cc[m++] = *a;
        if (ai != bi && m < 8) {
            const float t = (nz - a->z) / (b->z - a->z);
            cc[m].x = a->x + (b->x - a->x) * t; cc[m].y = a->y + (b->y - a->y) * t; cc[m].z = nz;
            cc[m].u = a->u + (b->u - a->u) * t; cc[m].v = a->v + (b->v - a->v) * t;
            m++;
        }
    }
    if (m < 3) return;
    pvtx_t p[8];
    const float ms = tp_mip ? 1.0f / (float)(1 << tp_mip) : 1.0f;   // (a mipmap's texels)
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    for (int i = 0; i < m; i++) {
        const float k = wcam.focal / c[i].z;
        p[i].x = wcam.cx + c[i].x * k; p[i].y = wcam.cy - c[i].y * k;
        p[i].w = c[i].z * 0.125f * tp_far; p[i].u = c[i].u * ms; p[i].v = c[i].v * ms;
        if (p[i].x < x0) x0 = p[i].x;
        if (p[i].x > x1) x1 = p[i].x;
        if (p[i].y < y0) y0 = p[i].y;
        if (p[i].y > y1) y1 = p[i].y;
    }
    if (x1 < vpx0 || x0 >= vpx0 + vpw || y1 < vpy0 || y0 >= vpy0 + vph) return;   // off the picture
    tp_sub = true;
    for (int i = 1; i + 1 < m; i++) { tri_persp(p[0], p[i], p[i + 1], slot, true, lut, colour); w_tm_tris++; }
    tp_sub = false;
}
// lit (k) and hazed (f) for a face with world normal n (not of length 1) and depth z
enum { WF_LEVEL = 8, WF_KEY = 16 };              // W_FACES flags b3: the colour byte is the face's light
                                                // (255 full); b4: the colour byte is a see-through texel
static void UB_NEAR(3, w_light)(const float *n, float z, int flags, float *k, float *f) {
    *k = 1.f; *f = 0.f;
    if (flags & WF_SHADE) {
        const float len = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        float d = len > 0 ? (n[0] * w_sun[0] + n[1] * w_sun[1] + n[2] * w_sun[2]) / len : 1.f;
        if (flags & WF_TWO) d = fabsf(d);
        *k = 0.45f + 0.55f * (d > 0 ? d : 0);
    }
    if ((flags & WF_FOG) && wcam.fog1 > wcam.fog0) {
        const float t = (z - wcam.fog0) / (wcam.fog1 - wcam.fog0);
        *f = t < 0 ? 0 : t > 1 ? 1 : t;
    }
}
static void UB_NEAR(6, w_face)(const float (*wp)[3], const wv_t *cv, int n, unsigned colour, int slot, int flags) {
    const float ux = wp[1][0] - wp[0][0], uy = wp[1][1] - wp[0][1], uz = wp[1][2] - wp[0][2];
    const float vx = wp[2][0] - wp[0][0], vy = wp[2][1] - wp[0][1], vz = wp[2][2] - wp[0][2];
    const float nrm[3] = { uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx };
    if (!(flags & WF_TWO)) {                    // a back face: away from the eye
        const float s = nrm[0] * (wcam.ex - wp[0][0]) + nrm[1] * (wcam.ey - wp[0][1]) + nrm[2] * (wcam.ez - wp[0][2]);
        if (s <= 0) return;
    }
    // all of it off one side of the picture (every corner in front of the eye): nothing to light,
    // clip or set up
    {
        bool all_front = true;
        for (int i = 0; i < n; i++) if (cv[i].z < wcam.near_) { all_front = false; break; }
        if (all_front) {
            const float xr = (float)(vpx0 + vpw) - wcam.cx, xl = (float)vpx0 - wcam.cx;
            const float yb = (float)(vpy0 + vph) - wcam.cy, yt = (float)vpy0 - wcam.cy;
            int r = 0, l = 0, b = 0, t = 0;
            for (int i = 0; i < n; i++) {
                const float fx = cv[i].x * wcam.focal, fy = -cv[i].y * wcam.focal, z = cv[i].z;
                r += fx >= xr * z; l += fx < xl * z; b += fy >= yb * z; t += fy < yt * z;
            }
            if (r == n || l == n || b == n || t == n) return;
        }
    }
    float zs = 0, zmin = 1e30f;
    for (int i = 0; i < n; i++) { zs += cv[i].z; if (cv[i].z < zmin) zmin = cv[i].z; }
    if (zmin > wcam.fog1 && (flags & WF_FOG)) return;   // all haze: the sky's ground is there
    float k, f;
    w_light(nrm, zs / n, flags, &k, &f);
    if (flags & WF_LEVEL) k *= colour / 255.f;
    if (wsf_ftab) f = 0;                        // (the haze then along each span)
#if !(defined(UB_DEVICE) && UB_DEVICE)
    { static int flat = -1; if (flat < 0) flat = getenv("CPCSE_W_FLAT") != 0; if (flat) slot = 255; }
#endif
    if (slot < TEXS_MAX && texs_wl[slot] != 255) {
        // the mipmap level: the texels' spacing on the screen (the texture's area over the
        // face's area there), when the face is all in front
        tp_mip = 0;
        if (texm_n_of(slot)) {
            bool front = true;
            float sa = 0, ta = 0;
            for (int i = 0; i < n; i++) if (cv[i].z < wcam.near_) { front = false; break; }
            if (front) {
                for (int i = 0; i < n; i++) {
                    const wv_t *a = &cv[i], *b = &cv[(i + 1) % n];
                    const float ax = a->x / a->z, ay = a->y / a->z, bx = b->x / b->z, by = b->y / b->z;
                    sa += ax * by - bx * ay;
                    ta += a->u * b->v - b->u * a->v;
                }
                sa = fabsf(sa) * wcam.focal * wcam.focal; ta = fabsf(ta);
                if (sa > 1e-3f) tp_mip = mip_pick(slot, sqrtf(ta / sa));
            }
        }
        if (flags & WF_KEY) { tp_key = colour; if (tp_mip && texm_key_of(slot) != (int)colour) tp_mip = 0; }
        if (fd_bpp == 16) { w16_k = (int)(k * 32.f + .5f); w_poly(cv, n, slot, f > 0 ? w_lut(1.f, f) : 0, 0); w16_k = 32; }
        else w_poly(cv, n, slot, w_lut(k, f), 0);
        tp_key = -1; tp_mip = 0;
    } else if (fd_bpp == 16 && f <= 0) {
        w16_k = (int)(k * 32.f + .5f); w_poly(cv, n, -1, 0, colour); w16_k = 32;
    } else w_poly(cv, n, -1, 0, wsf_ftab ? shade_bd8(colour, k) : mix_bd8(shade_bd8(colour, k), wcam.haze, f));
}
static int w_page(void) { return pg_double ? pg_draw : 0; }
static int wvw_lo = -1;                         // the window's first vertex (-1: none)
void *copro_small_scratch(void) { place_3d(); wvw_lo = -1; return &w_work; }
static void wvw_load(int lo) {                  // the window from vertex lo
    if (lo + WVW_N > (int)WV_MAX) lo = (int)WV_MAX - WVW_N;
    if (lo < 0) lo = 0;
    const uint8_t *src = mem_ptr(WV_MEM + (uint32_t)lo * 6u);
    if (!src) { wvw_lo = -1; return; }
    get_run((uint8_t *)w_work.d.raw, src, WVW_N * 6);
    memset(w_work.d.done, 0, sizeof w_work.d.done);
    wvw_lo = lo;
}
// vertex id's world place (w) and camera place (c): from the window, or read on its own
static bool w_vertex(unsigned id, float *w, wv_t *c) {
    if (id >= WV_MAX) return false;
    const int i = (int)id - wvw_lo;
    if (wvw_lo >= 0 && i >= 0 && i < WVW_N) {
        const int16_t *r = w_work.d.raw[i];
        w[0] = r[0]; w[1] = r[1]; w[2] = r[2];
        float *k = w_work.d.cam[i];
        if (!(w_work.d.done[i >> 5] >> (i & 31) & 1u)) {
            wv_t t;
            w_view(w[0], w[1], w[2], &t);
            k[0] = t.x; k[1] = t.y; k[2] = t.z;
            w_work.d.done[i >> 5] |= 1u << (i & 31);
        }
        c->x = k[0]; c->y = k[1]; c->z = k[2];
        return true;
    }
    const uint8_t *v = mem_ptr(WV_MEM + id * 6u);
    if (!v) return false;
    w[0] = (int16_t)(v[0] | v[1] << 8); w[1] = (int16_t)(v[2] | v[3] << 8); w[2] = (int16_t)(v[4] | v[5] << 8);
    w_view(w[0], w[1], w[2], c);
    return true;
}
// one face (its 15 bytes as stored): the vertex window moved to take it in, its corners turned,
// its slot this frame (TEX_ANIM) and its texels' slide (TEX_SCROLL), drawn
static void UB_NEAR(7, w_draw_fc)(const uint8_t *fc) {
    w_tm_faces++;
    const unsigned id[4] = { fc[0] | fc[1] << 8, fc[2] | fc[3] << 8, fc[4] | fc[5] << 8, fc[6] | fc[7] << 8 };
    if (id[0] == 0xFFFF) return;
    const int n = id[3] == 0xFFFF ? 3 : 4;
    // the window: moved to take this face in (forward from its lowest vertex, or back to
    // end at its highest), unless its corners are further apart than the window is long
    unsigned lo = id[0], hi = id[0];
    for (int k = 1; k < n; k++) { if (id[k] < lo) lo = id[k]; if (id[k] > hi) hi = id[k]; }
    if (hi < WV_MAX && hi - lo < WVW_N && (wvw_lo < 0 || (int)lo < wvw_lo || (int)hi >= wvw_lo + WVW_N))
        wvw_load(wvw_lo >= 0 && (int)lo < wvw_lo ? (int)hi - (WVW_N - 1) : (int)lo);
    float wp[4][3];
    wv_t cv[4];
    bool front = false;
    for (int k = 0; k < n; k++) {
        if (!w_vertex(id[k], wp[k], &cv[k])) return;
        if (cv[k].z >= wcam.near_) front = true;
    }
    if (!front) return;
    int slot = fc[9];
    float su = 0, sv = 0;
    if (slot < 16) { su = w_su[slot]; sv = w_sv[slot]; slot = w_slot_now[slot]; }
    cv[0].u = fc[11] + su; cv[0].v = fc[12] + sv; cv[1].u = fc[13] + su; cv[1].v = fc[12] + sv;
    cv[2].u = fc[13] + su; cv[2].v = fc[14] + sv; cv[3].u = fc[11] + su; cv[3].v = fc[14] + sv;
    if (n == 3) { cv[2].u = fc[11] + su; }      // a triangle: u0 v0, u1 v0, u0 v1
    w_face((const float (*)[3])wp, cv, n, fc[8], slot, fc[10]);
}
static void UB_NEAR(8, w_draw)(unsigned first, unsigned count) {
    pg_cur = w_page();
    wvw_lo = -1;                                // (the camera or the vertices may have changed)
    unsigned last = first + count;
    if (last > WF_MAX) last = WF_MAX;
    for (unsigned b = first; b < last; b += WFC_N) {
        const unsigned nb = last - b < WFC_N ? last - b : WFC_N;
        const uint8_t *src = mem_ptr(WF_MEM + b * WF_SIZE);
        if (!src) break;
        get_run(w_work.d.faces, src, (int)(nb * WF_SIZE));
        for (unsigned j = 0; j < nb; j++) w_draw_fc(w_work.d.faces + j * WF_SIZE);
    }
    pg_cur = -1;
}
// face fi on its own (W_DRAWV: the faces of the cells seen)
static void w_face_one(unsigned fi) {
    if (fi >= WF_MAX) return;
    const uint8_t *src = mem_ptr(WF_MEM + fi * WF_SIZE);
    if (!src) return;
    uint8_t fc[WF_SIZE];
    get_run(fc, src, (int)WF_SIZE);
    w_draw_fc(fc);
}
// solid model id at x y z, turned by yaw (about z), pitch (about y), roll (about x), 0-255 a
// turn, scale/256 units a model unit
static const uint8_t *w_rec;                    // W_MODELS: the colour set the model is drawn in (0: its own)
static void UB_NEAR(9, w_model)(int id, float x, float y, float z, uint8_t yaw, uint8_t pitch, uint8_t roll, float scale, int flags) {
    uint8_t *m = model_mem(id);
    if (!m || !m[MD_NV] || !m[MD_NF]) return;
    const float sa = sin_table[yaw] / 255.f, ca = sin_table[(yaw + 64) & 0xFF] / 255.f;
    const float sp = sin_table[pitch] / 255.f, cp = sin_table[(pitch + 64) & 0xFF] / 255.f;
    const float sr = sin_table[roll] / 255.f, cr = sin_table[(roll + 64) & 0xFF] / 255.f;
    const int nv = m[MD_NV] < MODEL_VMAX ? m[MD_NV] : MODEL_VMAX;
    float (*const wpv)[3] = w_work.m.wpv;
    wv_t *const cvv = w_work.m.cvv;
    bool front = false;
    w_tm_verts += (uint32_t)nv;
    for (int v = 0; v < nv; v++) {
        const float mx = (int8_t)m[MD_VERTS + 3 * v], my = (int8_t)m[MD_VERTS + 3 * v + 1], mz = (int8_t)m[MD_VERTS + 3 * v + 2];
        const float y1 = my * cr - mz * sr, z1 = my * sr + mz * cr;          // roll, about x
        const float x2 = mx * cp - z1 * sp, z2 = mx * sp + z1 * cp;          // pitch, about y (nose down for +)
        const float x3 = x2 * ca - y1 * sa, y3 = x2 * sa + y1 * ca;          // yaw, about z
        wpv[v][0] = x + x3 * scale; wpv[v][1] = y + y3 * scale; wpv[v][2] = z + z2 * scale;
        w_view(wpv[v][0], wpv[v][1], wpv[v][2], &cvv[v]);
        if (cvv[v].z >= wcam.near_) front = true;
    }
    if (!front) return;
    pg_cur = w_page();
    const int slot = m[MD_TEX];
    const uint8_t *uvs = slot < TEXS_MAX ? mem_ptr(MODEL_UV_MEM + (uint32_t)id * 512u) : 0;
    for (int f = 0; f < m[MD_NF]; f++) {
        const uint8_t *fc = m + MD_FACES + 6 * f;
        const int n = fc[3] == 255 ? 3 : 4;
        float wp[4][3];
        wv_t cv[4];
        bool bad = false;
        for (int k = 0; k < n; k++) {
            if (fc[k] >= nv) { bad = true; break; }
            wp[k][0] = wpv[fc[k]][0]; wp[k][1] = wpv[fc[k]][1]; wp[k][2] = wpv[fc[k]][2];
            cv[k] = cvv[fc[k]];
            cv[k].u = uvs ? uvs[8 * f + 2 * k] : 0; cv[k].v = uvs ? uvs[8 * f + 2 * k + 1] : 0;
        }
        if (bad) continue;
        w_tm_faces++;
        w_face((const float (*)[3])wp, cv, n, w_rec ? w_rec[fc[4]] : fc[4], uvs ? slot : 255, (m[MD_SHADE] ? WF_SHADE : 0) | flags);
    }
    pg_cur = -1;
}
// the sky (ns colours from the horizon up, a band each sstep/1024 of a radian or so) and the
// ground (ng colours from the horizon down), seen from the camera now, over the whole picture
// Paths: a closed loop of points (x y z, heading, roll) a model or the camera is put on by
// where along it (s: 65536 a lap), across it (d, along its banked right) and up (along its
// banked up). Any route an object or the camera follows: the CPC sends three numbers an object,
// the card interpolates and banks.
#define PATH_MEM  0x630000u                     // card memory: path p's points at p * 16K, 10 bytes each
#define PATH_MAX  4
#define PATH_PTS  1024
static uint16_t path_n[PATH_MAX];
typedef struct { float x, y, z, head, roll; float f[3], r[3], u[3]; } wpath_t;
static float path_ang(int16_t a) { return a * (6.28318531f / 65536.f); }
// the place s, d, up on path p (clamp: no lower than 0, the ground) -> false if no such path
static bool w_path_at(int p, unsigned s, float d, float up, bool clamp, wpath_t *o) {
    if (p < 0 || p >= PATH_MAX || path_n[p] < 2) return false;
    const unsigned n = path_n[p];
    const uint32_t q = (uint32_t)s * n;          // (16.16: the point and the way to the next)
    const unsigned i = (q >> 16) % n, j = (i + 1) % n;
    const float t = (q & 0xFFFF) / 65536.f;
    const uint8_t *a = mem_ptr(PATH_MEM + (uint32_t)p * 16384u + i * 10u), *b = mem_ptr(PATH_MEM + (uint32_t)p * 16384u + j * 10u);
    if (!a || !b) return false;
    #define RD16(m, k) ((int16_t)((m)[k] | (m)[(k) + 1] << 8))
    const float ha = path_ang(RD16(a, 6)), hb = path_ang(RD16(b, 6));
    float dh = hb - ha;
    if (dh > 3.14159265f) dh -= 6.28318531f;
    if (dh < -3.14159265f) dh += 6.28318531f;
    o->head = ha + dh * t;
    o->roll = ((int8_t)a[8] + ((int8_t)b[8] - (int8_t)a[8]) * t) * (6.28318531f / 256.f);
    const float px = RD16(a, 0) + (RD16(b, 0) - RD16(a, 0)) * t, py = RD16(a, 2) + (RD16(b, 2) - RD16(a, 2)) * t;
    const float pz = RD16(a, 4) + (RD16(b, 4) - RD16(a, 4)) * t;
    #undef RD16
    const float ch = cosf(o->head), sh = sinf(o->head), cr = cosf(o->roll), sr = sinf(o->roll);
    o->f[0] = ch; o->f[1] = sh; o->f[2] = 0;                      // forward, level
    o->r[0] = sh * cr; o->r[1] = -ch * cr; o->r[2] = sr;           // right, raised by the roll
    o->u[0] = -sh * sr; o->u[1] = ch * sr; o->u[2] = cr;           // up, leaned by it
    o->x = px + o->r[0] * d + o->u[0] * up;
    o->y = py + o->r[1] * d + o->u[1] * up;
    o->z = pz + o->r[2] * d + o->u[2] * up;
    if (clamp && o->z < up) o->z = up;
    return true;
}
// a billboard: texture slot (w x h dots) as a square of half-size hs at x y z, facing the camera,
// its texels of value key (0-255; -1 none) see-through; hazed (flags b1) like the faces
static void w_sprite(int slot, float x, float y, float z, float hs, int key, int flags) {
    if (slot >= TEXS_MAX || texs_wl[slot] == 255) return;
    wv_t cc;                                    // nearer than twice its size: not drawn (the camera
    w_view(x, y, z, &cc);                       // inside a billboard would see nothing else)
    if (cc.z < 2.f * hs) return;
    const float tw = (float)(1 << texs_wl[slot]) - 0.01f, th = (float)(1 << texs_hl[slot]) - 0.01f;
    wv_t c[4];
    static const int8_t sx[4] = { -1, 1, 1, -1 }, sy[4] = { 1, 1, -1, -1 };
    for (int k = 0; k < 4; k++) {
        const float ox = sx[k] * hs, oy = sy[k] * hs;
        w_view(x + wcam.r[0] * ox + wcam.u[0] * oy, y + wcam.r[1] * ox + wcam.u[1] * oy, z + wcam.r[2] * ox + wcam.u[2] * oy, &c[k]);
        c[k].u = sx[k] > 0 ? tw : 0; c[k].v = sy[k] > 0 ? 0 : th;
    }
    float k = 1.f, f = 0.f;
    const float nrm[3] = { 0, 0, 1 };
    w_light(nrm, c[0].z, flags & WF_FOG, &k, &f);
    pg_cur = w_page();
    tp_key = key;
    w_poly(c, 4, slot, w_lut(1.f, c8_pal && wsf_ftab ? 0.f : f), 0);
    tp_key = -1;
    pg_cur = -1;
}

// ---- queries and batches: what a ray meets, points on the screen, models by the batch in colour
// sets, particles, 3D lines
#define W_REC_MEM (W_SCRATCH + 8192u)            // card memory: 8 colour sets, 256 bytes each
// Moller-Trumbore: the ray o + t d (d of length 1) against the triangle a b c -> t, or -1
static float w_ray_tri(const float *o, const float *d, const float *a, const float *b, const float *c) {
    const float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    const float pv[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
    const float det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
    if (fabsf(det) < 1e-6f) return -1.f;
    const float inv = 1.f / det, tv[3] = { o[0] - a[0], o[1] - a[1], o[2] - a[2] };
    const float u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * inv;
    if (u < 0.f || u > 1.f) return -1.f;
    const float qv[3] = { tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0] };
    const float v = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) * inv;
    if (v < 0.f || u + v > 1.f) return -1.f;
    return (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * inv;
}
// W_RAY: the nearest of faces first..first+count-1 and the spheres (x y z r) along o + t d, t in
// 0..maxd -> kind (0 none, 1 a face, 2 a sphere), its number, t, the point
static void w_ray(const float *o, float *d, float maxd, unsigned first, unsigned count, int ns) {
    const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    int kind = 0; unsigned idx = 0; float best = maxd;
    if (len > 0) {
        d[0] /= len; d[1] /= len; d[2] /= len;
        // (as W_DRAW reads them: 16 faces a run, the vertices through the window)
        wvw_lo = -1;
        unsigned last = first + count;
        if (last > WF_MAX) last = WF_MAX;
        for (unsigned b = first; b < last; b += WFC_N) {
            const unsigned nb = last - b < WFC_N ? last - b : WFC_N;
            const uint8_t *src = mem_ptr(WF_MEM + b * WF_SIZE);
            if (!src) break;
            get_run(w_work.d.faces, src, (int)(nb * WF_SIZE));
            for (unsigned j = 0; j < nb; j++) {
                const uint8_t *fc = w_work.d.faces + j * WF_SIZE;
                const unsigned id[4] = { fc[0] | fc[1] << 8, fc[2] | fc[3] << 8, fc[4] | fc[5] << 8, fc[6] | fc[7] << 8 };
                if (id[0] == 0xFFFF) continue;
                w_tm_faces++;
                const int n = id[3] == 0xFFFF ? 3 : 4;
                unsigned lo = id[0], hi = id[0];
                for (int k = 1; k < n; k++) { if (id[k] < lo) lo = id[k]; if (id[k] > hi) hi = id[k]; }
                if (hi < WV_MAX && hi - lo < WVW_N && (wvw_lo < 0 || (int)lo < wvw_lo || (int)hi >= wvw_lo + WVW_N))
                    wvw_load(wvw_lo >= 0 && (int)lo < wvw_lo ? (int)hi - (WVW_N - 1) : (int)lo);
                float v[4][3];
                bool bad = false;
                for (int k = 0; k < n && !bad; k++) {
                    const int wi = (int)id[k] - wvw_lo;
                    if (id[k] >= WV_MAX) bad = true;
                    else if (wvw_lo >= 0 && wi >= 0 && wi < WVW_N) { const int16_t *r = w_work.d.raw[wi]; v[k][0] = r[0]; v[k][1] = r[1]; v[k][2] = r[2]; }
                    else {
                        const uint8_t *q = mem_ptr(WV_MEM + id[k] * 6u);
                        if (!q) bad = true;
                        else { v[k][0] = (int16_t)(q[0] | q[1] << 8); v[k][1] = (int16_t)(q[2] | q[3] << 8); v[k][2] = (int16_t)(q[4] | q[5] << 8); }
                    }
                }
                if (bad) continue;
                float t = w_ray_tri(o, d, v[0], v[1], v[2]);
                if (n == 4) { const float t2 = w_ray_tri(o, d, v[0], v[2], v[3]); if (t2 >= 0 && (t < 0 || t2 < t)) t = t2; }
                if (t >= 0 && t < best) { best = t; kind = 1; idx = b + j; }
            }
        }
        wvw_lo = -1;
    }
    for (int i = 0; i < ns; i++) {
        const float cx = s16(), cy = s16(), cz = s16(), r = s16();
        if (len <= 0) continue;
        const float oc[3] = { o[0] - cx, o[1] - cy, o[2] - cz };
        const float bq = oc[0] * d[0] + oc[1] * d[1] + oc[2] * d[2];
        const float cq = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - r * r;
        const float disc = bq * bq - cq;
        if (disc < 0) continue;
        float t = -bq - sqrtf(disc);
        if (t < 0) t = -bq + sqrtf(disc);        // (from inside it: where it leaves)
        if (t >= 0 && t < best) { best = t; kind = 2; idx = (unsigned)i; }
    }
    out_int(kind, 1, false);
    out_int(idx, 2, false);
    out_int(kind ? (int64_t)lroundf(best) : 0, 2, false);
    for (int k = 0; k < 3; k++) out_int(kind ? (int64_t)lroundf(o[k] + d[k] * best) : 0, 2, true);
}
// a camera-facing square of half-size hs in a colour, hazed, Z-tested (W_PARTS)
static void w_part(float x, float y, float z, float hs, unsigned colour) {
    wv_t c[4];
    static const int8_t sx[4] = { -1, 1, 1, -1 }, sy[4] = { 1, 1, -1, -1 };
    for (int k = 0; k < 4; k++)
        w_view(x + (wcam.r[0] * sx[k] + wcam.u[0] * sy[k]) * hs, y + (wcam.r[1] * sx[k] + wcam.u[1] * sy[k]) * hs,
               z + (wcam.r[2] * sx[k] + wcam.u[2] * sy[k]) * hs, &c[k]);
    float f = 0.f;
    if (wcam.fog1 > wcam.fog0) { f = (c[0].z - wcam.fog0) / (wcam.fog1 - wcam.fog0); f = f < 0 ? 0 : f > 1 ? 1 : f; }
    w_poly(c, 4, -1, 0, mix_bd8(colour, wcam.haze, f));
}
// a 3D line, clipped at the near plane, each dot Z-tested (W_LINES)
static void w_line(const float *a, const float *b, unsigned colour) {
    wv_t p, q;
    w_view(a[0], a[1], a[2], &p); w_view(b[0], b[1], b[2], &q);
    const float nz = wcam.near_;
    if (p.z < nz && q.z < nz) return;
    if (p.z < nz) { const float t = (nz - p.z) / (q.z - p.z); p.x += (q.x - p.x) * t; p.y += (q.y - p.y) * t; p.z = nz; }
    if (q.z < nz) { const float t = (nz - q.z) / (p.z - q.z); q.x += (p.x - q.x) * t; q.y += (p.y - q.y) * t; q.z = nz; }
    float x0 = wcam.cx + p.x * wcam.focal / p.z, y0 = wcam.cy - p.y * wcam.focal / p.z;
    float x1 = wcam.cx + q.x * wcam.focal / q.z, y1 = wcam.cy - q.y * wcam.focal / q.z;
    float i0 = 8.f / p.z, i1 = 8.f / q.z;       // 1 / (depth in eighths): straight across the screen
    {   // the part in the viewport (Liang-Barsky, half a dot out each side): x, y and 1/w from t0 to t1
        const float ex = x1 - x0, ey = y1 - y0;
        const float pp[4] = { -ex, ex, -ey, ey };
        const float qq[4] = { x0 - (vpx0 - 0.5f), (vpx0 + vpw - 0.5f) - x0, y0 - (vpy0 - 0.5f), (vpy0 + vph - 0.5f) - y0 };
        float t0 = 0.f, t1 = 1.f;
        for (int k = 0; k < 4; k++) {
            if (pp[k] == 0.f) { if (qq[k] < 0.f) return; continue; }
            const float r = qq[k] / pp[k];
            if (pp[k] < 0.f) { if (r > t1) return; if (r > t0) t0 = r; }
            else { if (r < t0) return; if (r < t1) t1 = r; }
        }
        const float ia = i0 + (i1 - i0) * t0, ib = i0 + (i1 - i0) * t1;
        x1 = x0 + ex * t1; y1 = y0 + ey * t1; x0 += ex * t0; y0 += ey * t0; i0 = ia; i1 = ib;
    }
    const float dx = x1 - x0, dy = y1 - y0;
    int n = (int)ceilf(fmaxf(fabsf(dx), fabsf(dy)));
    if (n > 2048) n = 2048;                     // (a line far longer than the picture: its first 2048 dots)
    if (n < 1) n = 1;
    for (int k = 0; k <= n; k++) {
        const float t = (float)k / n, iw = i0 + (i1 - i0) * t, w = 1.f / iw;
        const float zf = 65535.f * w / (w + 16.f);
        pix_z((int)lroundf(x0 + dx * t), (int)lroundf(y0 + dy * t), (uint16_t)(zf > 65534.f ? 65534.f : zf), colour);
    }
}

static UB_3D_DATA struct { float rz, uz, fz, ks, kg, yc; int ns, ng; const uint8_t *cols; int band, xs, y; unsigned col; } wsk;
static int UB_3D(w_band)(int x, unsigned *col) {       // the band at dot x of the row (wsk.yc): sky 0.., ground 1000..
    w_tm_evals++;
    const float xc = (x + 0.5f - wcam.cx) / wcam.focal, yc = wsk.yc;
    const float e = (xc * wsk.rz + yc * wsk.uz + wsk.fz) / sqrtf(xc * xc + yc * yc + 1.f);   // sine of the height
    if (e >= 0) { int k = (int)(e * wsk.ks); if (k >= wsk.ns) k = wsk.ns - 1; if (k < 0) k = 0; *col = wsk.cols[k]; return k; }
    int k = (int)(-e * wsk.kg); if (k >= wsk.ng) k = wsk.ng - 1; if (k < 0) k = 0;
    *col = wsk.cols[wsk.ns + k];
    return 1000 + k;
}
// the band changes between dot lo (band bl) and dot hi (band bh): found by halving (a band a few
// dots wide still found: each half whose ends differ is halved again), the row's spans so far
// drawn up to each change (wsk.xs, .band, .col: the span being built)
static void UB_3D(w_sky_split)(int lo, int bl, int hi, int bh, unsigned ch) {
    if (hi - lo <= 1) { span_flat(wsk.y, wsk.xs, hi, wsk.col); wsk.xs = hi; wsk.band = bh; wsk.col = ch; return; }
    const int mid = (lo + hi) >> 1;
    unsigned cm;
    const int bm = w_band(mid, &cm);
    if (bm != bl) w_sky_split(lo, bl, mid, bm, cm);
    if (bm != bh) w_sky_split(mid, bm, hi, bh, ch);
}
// In BD16: the same colours, each at the middle of its band and blended to the next one, dithered at the last bit
static void w_sky16(int ns, int ng, float ks, float kg, const uint8_t *cols) {
    uint16_t *const run = (uint16_t *)(void *)span_run - vpx0;
    const int xe = vpx0 + vpw;
    for (int y = vpy0; y < vpy0 + vph; y++) {
        const float yc = (wcam.cy - (y + 0.5f)) / wcam.focal;
        const uint8_t *const dith = w16_dith[y & 3];
        int a[3] = { 0, 0, 0 }, b[3];
        for (int x = vpx0 - 16; x < xe; ) {
            const int n = x < vpx0 ? 16 : xe - x < 16 ? xe - x : 16, x1 = x + n;
            const float xc = (x1 - wcam.cx) / wcam.focal;
            const float e = (xc * wcam.r[2] + yc * wcam.u[2] + wcam.f[2]) / sqrtf(xc * xc + yc * yc + 1.f);
            const bool up = e >= 0;
            const uint8_t *const c = up ? cols : cols + ns;
            const int m = (up ? ns : ng) - 1;
            float q = (up ? e * ks : -e * kg) - 0.5f;
            q = q < 0 ? 0 : q > (float)m ? (float)m : q;
            const int i = (int)q, j = i < m ? i + 1 : m, t = (int)((q - (float)i) * 256.f);
            const unsigned c0 = c8_16(c[i]), c1 = c8_16(c[j]);
            b[0] = (int)((c0 >> 10) * (256 - t) + (c1 >> 10) * t) << 8;
            b[1] = (int)((c0 >> 5 & 31) * (256 - t) + (c1 >> 5 & 31) * t) << 8;
            b[2] = (int)((c0 & 31) * (256 - t) + (c1 & 31) * t) << 8;
            w_tm_evals++;
            if (x >= vpx0) {
                const int dg = (b[0] - a[0]) / n, dr = (b[1] - a[1]) / n, db = (b[2] - a[2]) / n;
                int g = a[0], r = a[1], bl = a[2];
                if (!(dg | dr | db) && !((g | r | bl) & 0xFFFF)) {      // (one colour, exact: no dither to do)
                    const uint16_t c = (uint16_t)(g >> 16 << 10 | r >> 16 << 5 | bl >> 16);
                    for (int p = x; p < x1; p++) run[p] = c;
                } else for (int p = x; p < x1; p++, g += dg, r += dr, bl += db) {
                    const int d = dith[p & 3] << 11;
                    run[p] = (uint16_t)((g + d) >> 16 << 10 | (r + d) >> 16 << 5 | (bl + d) >> 16);
                }
            }
            memcpy(a, b, sizeof a);
            x = x1;
        }
        fd_run16(y + PAGE_LINES * pg_cur, vpx0, xe - 1, run + vpx0);
    }
    pg_cur = -1;
}
static void w_sky(int ns, int ng, int sstep, int gstep, const uint8_t *cols) {
    if (ns < 1 || ng < 1) return;
    pg_cur = w_page();
    if (fd_vram && fd_bpp == 16 && vpx0 >= 0 && vpw <= 512 && vpx0 + vpw <= imgw && vpy0 >= 0 && vpy0 + vph <= imgh) {
        w_sky16(ns, ng, sstep > 0 ? 1024.f / sstep : 0, gstep > 0 ? 1024.f / gstep : 0, cols);
        return;
    }
    wsk.rz = wcam.r[2]; wsk.uz = wcam.u[2]; wsk.fz = wcam.f[2];
    wsk.ks = sstep > 0 ? 1024.f / sstep : 0; wsk.kg = gstep > 0 ? 1024.f / gstep : 0;
    wsk.ns = ns; wsk.ng = ng; wsk.cols = cols;
    const int xe = vpx0 + vpw;
    for (int y = vpy0; y < vpy0 + vph; y++) {
        wsk.yc = (wcam.cy - (y + 0.5f)) / wcam.focal;
        unsigned col, c2;
        wsk.band = w_band(vpx0, &col); wsk.col = col; wsk.xs = vpx0; wsk.y = y;
        for (int x = vpx0; x < xe; ) {
            const int nx = x + 16 < xe ? x + 16 : xe - 1;
            if (nx <= x) break;
            const int b = w_band(nx, &c2);
            if (b != wsk.band) w_sky_split(x, wsk.band, nx, b, c2);   // where it changes: halved
            x = nx;
        }
        span_flat(y, wsk.xs, xe, wsk.col);
    }
    pg_cur = -1;
}

#include "copro_world2.inc"
static void w_camera_rest(void) {               // W_CAMERA's operands after the eye
    const float k = 6.28318531f / 65536.f;
    const float a = a16() * k, p = a16() * k, q = a16() * k;
    wcam.focal = a16(); wcam.near_ = a16(); wcam.fog0 = a16(); wcam.fog1 = a16(); wcam.haze = a8();
    if (wcam.focal < 1) wcam.focal = 1;
    if (wcam.near_ < 1) wcam.near_ = 1;
    const float ca = cosf(a), sa = sinf(a), cp = cosf(p), sp = sinf(p), cq = cosf(q), sq = sinf(q);
    const float f0[3] = { ca * cp, sa * cp, sp }, r0[3] = { sa, -ca, 0 }, u0[3] = { -ca * sp, -sa * sp, cp };
    for (int i = 0; i < 3; i++) {
        wcam.f[i] = f0[i];
        wcam.r[i] = r0[i] * cq + u0[i] * sq;
        wcam.u[i] = u0[i] * cq - r0[i] * sq;
    }
    wcam.cx = vpx0 + vpw * 0.5f; wcam.cy = vpy0 + vph * 0.5f;
}
#include "copro_terrain.inc"
#include "copro_rt.inc"
#include "copro_scope.inc"

// ---------------------------------------------------------------- P1: tiles and hardware sprites
// VRAM in P1 (V9990 manual 10.1): layer A's patterns from 0, B's from 0x40000, 32 to a 128-byte
// row, 8 rows each; names (2 bytes, 64 x 64) A at 0x7C000, B at 0x7E000; the sprite table
// (125 x Y N X attr) at 0x3FE00; sprite patterns from R#25 (8: 0x20000), 16 to a row of
// 16 lines. Layer A's patterns 4096 up share the sprites' place.
#define P1_NAMES_A 0x7C000u
#define P1_NAMES_B 0x7E000u
#define P1_SPAT    0x3FE00u
#define P1_SPRGEN  0x20000u
#define HSPR_MAX   125
static UB_3D_DATA int16_t hs_x[HSPR_MAX], hs_y[HSPR_MAX];
static UB_3D_DATA bool hs_on[HSPR_MAX];
static UB_3D_DATA uint8_t hs_attr[HSPR_MAX];               // the sprite table's attribute byte, X's bits apart
static UB_3D_DATA int16_t hs_vx[HSPR_MAX], hs_vy[HSPR_MAX], hs_bx0[HSPR_MAX], hs_by0[HSPR_MAX], hs_bx1[HSPR_MAX], hs_by1[HSPR_MAX];
static void hs_write(int n) {                   // its place into the sprite table; inside v9990_lock
    const uint32_t a = P1_SPAT + (uint32_t)n * 4u;
    const int x = hs_x[n] < -16 ? -16 : hs_x[n] > 1007 ? 1007 : hs_x[n];
    const int y = hs_y[n] < -16 ? -16 : hs_y[n] > 239 ? 239 : hs_y[n];
    v9990_vram_write(a, (uint8_t)(y - 1));      // shown at Y + 1
    v9990_vram_write(a + 2, (uint8_t)(x & 255));
    v9990_vram_write(a + 3, (uint8_t)(((x >> 8) & 3) | hs_attr[n]));   // X rolls at 1024
}
static void nib_write(uint32_t a, int x, int v) {     // inside v9990_lock
    const uint8_t b = v9990_vram_read(a);
    v9990_vram_write(a, (x & 1) ? (uint8_t)((b & 0xF0) | (v & 15)) : (uint8_t)((b & 0x0F) | (v & 15) << 4));
}
static uint32_t p1_pat(int layer, int pat, int row) {
    return (layer ? 0x40000u : 0u) + (uint32_t)(pat >> 5 & 255) * 1024u + (uint32_t)row * 128u + (uint32_t)(pat & 31) * 4u;
}
static uint32_t hs_pat(int n, int row) {
    return P1_SPRGEN + (uint32_t)(n >> 4 & 15) * 2048u + (uint32_t)row * 128u + (uint32_t)(n & 15) * 8u;
}
// a shape's dot: its value & 15, 0 where it is see-through
static int shape_dot(int id, int x, int y) {
    if (id < 0 || id >= SPR_MAX || !spr[id].defined || x >= spr[id].w || y >= spr[id].h) return 0;
    const uint8_t *d = spr_data(id), *m = spr_mask(id);
    const int i = y * spr[id].w + x;
    return (m && m[i]) || d[i] != spr[id].key ? d[i] & 15 : 0;
}
static const uint8_t p1_colours[16][3] = {      // the palettes' start: 16 colours, 5 bits each
    {0,0,0}, {0,0,20}, {20,0,0}, {20,0,20}, {0,20,0}, {0,20,20}, {20,20,0}, {22,22,22},
    {11,11,11}, {8,8,31}, {31,8,8}, {31,8,31}, {8,31,8}, {8,31,31}, {31,31,8}, {31,31,31} };
static void p1_setup(void) {
    for (uint32_t a = 0; a < 0x80000u; a += 4096u) {       // a lock a 4K block
        v9990_lock();
        for (uint32_t i = 0; i < 4096u; i++) v9990_vram_write(a + i, 0);
        v9990_unlock();
    }
    v9990_lock();
    for (int layer = 0; layer < 2; layer++)            // the font: patterns 32-127, colour 15
        for (int ch = 32; ch < 128; ch++)
            for (int r = 0; r < 8; r++)
                for (int c = 0; c < 8; c++)
                    if (font_ub8[ch * 8 + r] & (0x80 >> c)) nib_write(p1_pat(layer, ch, r) + (c >> 1), c, 15);
    for (int n = 0; n < HSPR_MAX; n++) {
        v9990_vram_write(P1_SPAT + n * 4u + 3, 0x10); hs_on[n] = false; hs_attr[n] = 0x10;
        hs_vx[n] = hs_vy[n] = 0;
    }
    for (int n = 0; n < 64; n++) v9990_set_palette(n, p1_colours[n & 15][0], p1_colours[n & 15][1], p1_colours[n & 15][2]);
    scr_ax = scr_ay = scr_bx = scr_by = 0;
    apply_scroll(0);
    v9990_unlock();
}
static void p1_name(int layer, int col, int row, unsigned pat) {   // inside v9990_lock
    const uint32_t a = (layer ? P1_NAMES_B : P1_NAMES_A) + (uint32_t)((row & 63) * 64 + (col & 63)) * 2u;
    v9990_vram_write(a, (uint8_t)pat); v9990_vram_write(a + 1, (uint8_t)(pat >> 8 & 0x1F));
}
static bool hs_hit(int a, int b) {
    if (a < 0 || b < 0 || a >= HSPR_MAX || b >= HSPR_MAX || !hs_on[a] || !hs_on[b]) return false;
    return hs_x[a] < hs_x[b] + 16 && hs_x[b] < hs_x[a] + 16 && hs_y[a] < hs_y[b] + 16 && hs_y[b] < hs_y[a] + 16;
}

// ---------------------------------------------------------------- the V9990 as a text console
// B3: 512 x 212, 4 bits a dot, palette entries 0-15 = the CPC's inks. 25 rows of 8 lines from
// line 6; 80 cells of 6 dots (mode 2), 40 of 12 or 20 of 24, from dot 16. The font's glyphs
// are 7 dots wide: columns 3 and 4 are merged to make 6.
#define CON_W 80
#define CON_H 25
static bool con_on;
static int con_mode = 1;
// the cells (character, pen, paper) in card memory: touched a character at a time, so PSRAM is
// as good as SRAM here, and SRAM is short
#define CON_MEM 0x640000u                       // card memory: 80 x 25 characters, then pens, then papers
#define con_ch    ((uint8_t (*)[CON_W])mem_ptr_nz(CON_MEM))
#define con_pen   ((uint8_t (*)[CON_W])mem_ptr_nz(CON_MEM + CON_W * CON_H))
#define con_paper ((uint8_t (*)[CON_W])mem_ptr_nz(CON_MEM + 2 * CON_W * CON_H))
static int con_cols(void) { return 20 << con_mode; }
static void con_cell(int col, int row, bool cursor) {
    if (col < 0 || row < 0 || col >= con_cols() || row >= CON_H) return;
    const int scale = 4 >> con_mode, x0 = 16 + col * 6 * scale, y0 = 6 + row * 8;
    const uint8_t *g = font_ub8 + con_ch[row][col] * 8;
    const unsigned fg = cursor ? con_paper[row][col] : con_pen[row][col];
    const unsigned bg = cursor ? con_pen[row][col] : con_paper[row][col];
    if (fd_vram && fd_bpp == 4 && !(x0 & 1)) {  // (B3: two dots a byte, a cell whole bytes) as wput puts them
        const int nb = 3 * scale;               // bytes a row: 6 x scale dots
        for (int r = 0; r < 8; r++) {
            const uint8_t b = g[r];
            const uint8_t six = (uint8_t)((b & 0xE0) | ((b & 0x18) ? 0x10 : 0) | (b & 0x06) << 1);
            const uint32_t l = (uint32_t)((y0 + r) & fd_hm) * (uint32_t)fd_lb + ((uint32_t)x0 >> 1);
            for (int k = 0; k < nb; k++) {
                const int da = 2 * k / scale, db = (2 * k + 1) / scale;   // the glyph columns of its two dots
                const unsigned va = (six & (0x80 >> da)) ? fg : bg, vb = (six & (0x80 >> db)) ? fg : bg;
                *fd_at(l + (uint32_t)k) = (uint8_t)((va & 15) << 4 | (vb & 15));
            }
        }
        copro_work.dots += (uint32_t)(8 * 6 * scale);
        return;
    }
    v9990_lock();
    for (int r = 0; r < 8; r++) {
        const uint8_t b = g[r];
        const uint8_t six = (uint8_t)((b & 0xE0) | ((b & 0x18) ? 0x10 : 0) | (b & 0x06) << 1);   // cols 0-2, 3|4, 5-6
        for (int c = 0; c < 6; c++) {
            const unsigned v = (six & (0x80 >> c)) ? fg : bg;
            for (int k = 0; k < scale; k++) wput(x0 + c * scale + k, y0 + r, v);
        }
    }
    v9990_unlock();
}
static void con_fill(int l, int r, int t, int b, int paper) {
    for (int y = t; y <= b && y < CON_H; y++)
        for (int x = l; x <= r && x < con_cols(); x++) {
            if (x < 0 || y < 0) continue;
            con_ch[y][x] = ' '; con_paper[y][x] = (uint8_t)(paper & 15); con_pen[y][x] = 1;
            con_cell(x, y, false);
        }
}
static void con_scroll(int l, int r, int t, int b, int n, int paper) {
    if (r >= con_cols()) r = con_cols() - 1;
    if (b >= CON_H) b = CON_H - 1;
    if (l < 0 || t < 0 || l > r || t > b || n == 0) return;
    const int h = b - t + 1;
    if (n >= h || -n >= h) { con_fill(l, r, t, b, paper); return; }
    for (int i = 0; i < h; i++) {                       // rows moved, up (n > 0) or down
        const int y = n > 0 ? t + i : b - i, from = y + n;
        if (from < t || from > b) continue;
        memcpy(&con_ch[y][l], &con_ch[from][l], (size_t)(r - l + 1));
        memcpy(&con_pen[y][l], &con_pen[from][l], (size_t)(r - l + 1));
        memcpy(&con_paper[y][l], &con_paper[from][l], (size_t)(r - l + 1));
    }
    for (int y = t; y <= b; y++) for (int x = l; x <= r; x++) con_cell(x, y, false);
    if (n > 0) con_fill(l, r, b - n + 1, b, paper); else con_fill(l, r, t, t - n - 1, paper);
}

// ---------------------------------------------------------------- escape-time fractals (a job, row by row)
// FRACTAL_SET picks the formula: 0 Mandelbrot (z^2 + c, z from 0, c the dot), 1 Julia (z^2 + k, z
// the dot), 2 Burning Ship ((|re z| + i|im z|)^2 + c), 3 Tricorn (conj(z)^2 + c), 4 cubic (z^3 + c).
// A dot's colour: the escape count through FRACTAL_PALETTE's colours (cycled), or its inside colour.
static double m_cx = -0.5, m_cy = 0.0, m_w = 3.0;
static int m_target = 0, m_iter = 64, m_row = -1, m_cols = 256, m_rows = 212;
static uint32_t m_row_iters;                    // the last row's iterations (the timing model)
static uint8_t m_type;
static double m_kr = -0.8, m_ki = 0.156;         // Julia's constant
static uint8_t m_pal[2][64] = { { 0x03, 0x07, 0x0B, 0x1F, 0x3E, 0x7C, 0xFC, 0xF8, 0xF0, 0xE0, 0xE4, 0xE8, 0x6C, 0x2F, 0x13, 0x02 },
                                { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 } };   // [0] the V9990, [1] the canvas
static uint8_t m_pal_n[2] = { 16, 15 }, m_pal_in[2] = { 0, 0 };
static const double m_home[5][3] = { { -0.5, 0, 3 }, { 0, 0, 3.2 }, { -0.4, -0.5, 3.2 }, { -0.3, 0, 3.6 }, { 0, 0, 3 } };

// FRACTAL_IMAGE: the picture into card memory (m_target M_IMAGE), its dots' shape and format
#define M_IMAGE 4
static uint32_t m_at;
static double m_aspect = 1.0;
static uint8_t m_fmt;
// FRACTAL_SMOOTH: the colours a BD16 picture blends through, and the iterations once round them
static uint16_t m_sm[16];
static uint8_t m_sm_n;
static uint16_t m_sm_cycle = 32;

static double target_aspect(int target) {     // a dot's height over its width
    if (target == M_IMAGE) return m_aspect;
    if (target == 0) return 1.0;                // B1: square dots
    return target == 1 ? 0.5 : target == 2 ? 1.0 : 2.0;   // CPC modes 0, 1, 2 on a 4:3 screen
}

static void mandel_size(int target, int *cols, int *rows) {
    if (target == 0 && sf_mode) { *cols = (int)clip_w; *rows = (int)clip_h; }
    else if (target == 0) { *cols = v9990_image_width() < 256 ? v9990_image_width() : 256; *rows = 212; }
    else { *cols = 160 << (target - 1); *rows = 200; }
}

// the colour for an escape after n iterations (n = iter: inside)
static unsigned mandel_colour(int n, int target) {
    const int p = target != 0;
    if (n >= m_iter) return m_pal_in[p];
    if (target == M_IMAGE) return m_pal[1][n % (m_pal_n[1] ? m_pal_n[1] : 1)];
    if (p) {                                    // the canvas: as many inks as the mode has
        const int inks = target == 1 ? 15 : target == 2 ? 3 : 1, k = m_pal_n[1] < inks ? m_pal_n[1] : inks;
        return m_pal[1][n % (k ? k : 1)];
    }
    return m_pal[0][n % (m_pal_n[0] ? m_pal_n[0] : 1)];
}

// one dot's escape count n, in float (to deep zooms' limit) or double
#define FRACTAL_LOOP(T, cr0, ci0, BAIL)                                                             \
    {   T zr, zi, kr, ki;                                                                           \
        if (m_type == 1) { zr = (T)cr0; zi = (T)ci0; kr = (T)m_kr; ki = (T)m_ki; }                    \
        else { zr = 0; zi = 0; kr = (T)cr0; ki = (T)ci0; }                                          \
        T r2 = zr * zr, i2 = zi * zi;                                                               \
        switch (m_type) {                                                                           \
        case 2: while (n < m_iter && r2 + i2 <= (BAIL)) { const T a = zr < 0 ? -zr : zr, b = zi < 0 ? -zi : zi;   \
                    zi = 2 * a * b + ki; zr = r2 - i2 + kr; r2 = zr * zr; i2 = zi * zi; n++; } break;   \
        case 3: while (n < m_iter && r2 + i2 <= (BAIL)) { zi = -2 * zr * zi + ki; zr = r2 - i2 + kr; r2 = zr * zr; i2 = zi * zi; n++; } break;  \
        case 4: while (n < m_iter && r2 + i2 <= (BAIL)) { const T nr = zr * (r2 - 3 * i2) + kr;              \
                    zi = zi * (3 * r2 - i2) + ki; zr = nr; r2 = zr * zr; i2 = zi * zi; n++; } break;   \
        default: while (n < m_iter && r2 + i2 <= (BAIL)) { zi = 2 * zr * zi + ki; zr = r2 - i2 + kr; r2 = zr * zr; i2 = zi * zi; n++; } break;  \
        }                                                                                           \
        mag = (float)(r2 + i2);                                                                     \
    }
// (in flash: in SRAM they are no faster, measured 2027-01-01)
static float m_mag;                             // |z|^2 where it stopped
static __attribute__((noinline)) int mandel_f(float cr, float ci, float bail) { int n = 0; float mag; FRACTAL_LOOP(float, cr, ci, bail) m_mag = mag; return n; }
static __attribute__((noinline)) int mandel_d(double cr, double ci, float bail) { int n = 0; float mag; FRACTAL_LOOP(double, cr, ci, bail) m_mag = mag; return n; }
// BD16's colour for an escape after n iterations with |z|^2 = mag: the count and its fraction (how far
// past the bail-out it went), through FRACTAL_SMOOTH's colours
static float log2_near(float v) {               // (to 1/1000: the library's would take 1.5K of SRAM)
    union { float f; uint32_t u; } q = { v };
    const int e = (int)(q.u >> 23) - 127;
    q.u = (q.u & 0x7FFFFF) | 0x3F800000;
    const float m = q.f;
    return (float)e + (m - 1.f) * (1.4387257f + (m - 1.f) * (-0.6778370f + (m - 1.f) * (0.3218783f - 0.0827670f * (m - 1.f))));
}
static __attribute__((noinline)) unsigned mandel_smooth(int n, float mag) {
    if (n >= m_iter) return 0;
    const float l = log2_near(mag) * .5f;           // (log2 |z|: 4 or more, the bail-out being |z| = 16)
    float mu = (float)n + 3.f - (m_type == 4 ? log2_near(l) * 0.63093f : log2_near(l));
    if (!(mu > 0)) mu = 0;
    const float t = mu * (float)m_sm_n / (float)m_sm_cycle;
    const uint32_t f = (uint32_t)(t * 32.f), k = (f >> 5) % m_sm_n, w = f & 31;
    const uint32_t p = m_sm[k], q = m_sm[(k + 1) % m_sm_n];
    unsigned out = 0;
    for (int s = 0; s <= 10; s += 5) out |= (((p >> s & 31) * (32 - w) + (q >> s & 31) * w + 16) >> 5) << s;
    return out;
}
// a row of w colour numbers packed (0 a byte each, 1 two a byte, 2 as the CPC's mode 1): the bytes it makes
static __attribute__((noinline)) int pack_row(uint8_t *row, int w, int fmt) {
    int n = w;
    if (fmt == 1) {
        n = (w + 1) / 2;
        for (int i = 0; i < n; i++) row[i] = (uint8_t)(row[2 * i] << 4 | (2 * i + 1 < w ? row[2 * i + 1] & 15 : 0));
    } else if (fmt == 2) {
        n = (w + 3) / 4;
        for (int i = 0; i < n; i++) {
            unsigned b = 0;
            for (int k = 0; k < 4 && 4 * i + k < w; k++) { const unsigned c = row[4 * i + k]; b |= (c & 1) << (7 - k) | (c >> 1 & 1) << (3 - k); }
            row[i] = (uint8_t)b;
        }
    }
    return n;
}
static __attribute__((noinline)) void mandel_store(int y);
static __attribute__((noinline)) void pack_store(uint32_t a, const uint8_t *row, int n) {   // into card memory
    uint8_t *const p = mem_ptr(a), *const e = mem_ptr(a + (uint32_t)n - 1);
    if (p && e == p + n - 1) { texv_wrote(a, (uint32_t)n); memcpy(p, row, (size_t)n); copro_work.mem += (uint32_t)n; }
    else for (int i = 0; i < n; i++) mem_wr8(a + (uint32_t)i, row[i]);
}
static void mandel_deep(int y, int x) {         // (its format 3: the dots up to x of the row, 512 of them at the most, are in span_run)
    const int from = (x - 1) & ~511;            // as SURFACE's 16 bits, 256, 512 or 1024 dots a line
    const uint32_t a = m_at + (uint32_t)y * (m_cols > 512 ? 1024u : m_cols > 256 ? 512u : 256u) + (uint32_t)from;
    pack_store(a, span_run, x - from); pack_store(a + 0x40000u, span_run + 512, x - from);
}
static void mandel_store(int y) {               // FRACTAL_IMAGE: the row in span_run into card memory
    uint8_t *const row = span_run;
    if (m_fmt == 3) { mandel_deep(y, m_cols); return; }
    const int n = pack_row(row, m_cols, m_fmt);
    pack_store(m_at + (uint32_t)y * (uint32_t)n, row, n);
}
static uint32_t m_iters;                        // iterations done (the timing model, the bench)
// one row: each dot's place in float while the dots are far enough apart for float (to about a
// millionth of the width), else double; the main cardioid and the period-2 bulb (Mandelbrot)
// known to be inside without iterating; on the V9990 the row written as a run
static __attribute__((noinline)) void mandel_row(void) {
    const int y = m_row;
    const double step = m_w / m_cols, aspect = target_aspect(m_target);
    const double ci = m_cy + (y - m_rows / 2.0) * step * aspect;
    const bool fast = step > 1e-6;              // float is enough until deep zooms
    const double cr0 = m_cx - (m_cols / 2.0) * step;
    const float cr0f = (float)cr0, stepf = (float)step, cif = (float)ci;
    const bool image = m_target == M_IMAGE, deep = image && m_fmt == 3,
               smooth = m_sm_n && (deep || (m_target == 0 && fd_bpp == 16 && !c8_on));
    const float bail = smooth ? 256.f : 4.f;
    const bool runs = (m_target == 0 && m_cols <= 1024 && !smooth) || (image && !deep);
    uint8_t *const row = span_run;
    uint32_t iters = 0;
    for (int x = 0; x < m_cols; x++) {
        int n = 0;
        if (fast) {
            const float cr = cr0f + (float)x * stepf;
            if (m_type == 0) {
                const float xq = cr - 0.25f, q = xq * xq + cif * cif;
                if (q * (q + xq) <= 0.25f * cif * cif || (cr + 1) * (cr + 1) + cif * cif <= 0.0625f) n = m_iter;
            }
            if (n == 0) { n = mandel_f(cr, cif, bail); iters += (uint32_t)n; }
        } else {
            const double cr = cr0 + x * step;
            if (m_type == 0) {
                const double xq = cr - 0.25, q = xq * xq + ci * ci;
                if (q * (q + xq) <= 0.25 * ci * ci || (cr + 1) * (cr + 1) + ci * ci <= 0.0625) n = m_iter;
            }
            if (n == 0) { n = mandel_d(cr, ci, bail); iters += (uint32_t)n; }
        }
        const unsigned c = smooth ? mandel_smooth(n, m_mag) : mandel_colour(n, m_target);
        if (runs) row[x] = (uint8_t)c;
        else if (deep) { const int k = x & 511; row[k] = (uint8_t)c; row[k + 512] = (uint8_t)(c >> 8); if (k == 511 && x + 1 < m_cols) mandel_deep(y, x + 1); }
        else tdot(m_target, x, y, c);
    }
    if (image) mandel_store(y);
    else if (runs) row_put(0, y, m_cols, row);
    m_iters += iters;
    m_row_iters = iters;
    if (++m_row >= m_rows) m_row = -1;          // done
}
#undef FRACTAL_LOOP

// ---------------------------------------------------------------- the drawing as a window's bitmap
// IMAGE_PACK: each dot's colour (5 bits each) looked up in a table of the nearest of PACK_COLOURS' colours, 4 bits of
// each part (4096 bytes in card memory, made when the colours change). Dithered with a 4 x 4 pattern
#define PACK_MEM 0x644000u                      // card memory: the table
static uint16_t pk_col[16];
static uint8_t pk_n;
static bool pk_made;
static void pack_reset(void) {                  // SymbOS's own 16 colours (its first 4 are the CPC desktop's)
#define PK(r, g, b) ((g) * 33 / 16 << 10 | (r) * 33 / 16 << 5 | (b) * 33 / 16)
    static const uint16_t c[16] = { PK(15,15,8), PK(0,0,0), PK(15,8,0), PK(8,0,0), PK(0,15,15), PK(0,0,8), PK(8,8,15), PK(0,0,15),
                                    PK(15,15,15), PK(0,8,0), PK(0,15,0), PK(15,0,15), PK(15,15,0), PK(8,8,8), PK(15,8,8), PK(15,0,0) };
    memcpy(pk_col, c, sizeof c); pk_n = 16; pk_made = false;
}
static void pack_table(void) {
    uint8_t *const t = mem_ptr(PACK_MEM);
    if (!t) return;
    for (int i = 0; i < 4096; i++) {
        const int g = (i >> 8) * 33 / 16, r = (i >> 4 & 15) * 33 / 16, b = (i & 15) * 33 / 16;
        int best = 1 << 30, k = 0;
        for (int j = 0; j < pk_n; j++) {
            const int dg = g - (pk_col[j] >> 10 & 31), dr = r - (pk_col[j] >> 5 & 31), db = b - (pk_col[j] & 31);
            const int d = 4 * dg * dg + 3 * dr * dr + 2 * db * db;   // (the eye sees green best, blue worst)
            if (d < best) { best = d; k = j; }
        }
        t[i] = (uint8_t)k;
    }
    pk_made = true;
}
static void image_pack(int x, int y, int w, int h, uint32_t a, int fmt, int dith) {
    static const int8_t bayer[16] = { -15, 1, -11, 5, 9, -7, 13, -3, -9, 7, -13, 3, 15, -1, 11, -5 };
    if (w < 1 || h < 1 || w > 1024 || h > 1024 || fmt > 3 || (fmt == 3 && w > 340)) return;
    if (fmt == 3) {                             // 24 bits a dot, blue green red (a .BMP's)
        for (int j = 0; j < h; j++) {
            for (int i = 0; i < w; i++) {
                const int xx = x + i, yy = y + j; const bool in = xx >= 0 && yy >= 0 && xx < imgw && yy < imgh && fd_bpp >= 8;
                const unsigned v = in ? wget_raw(xx, yy + PAGE_LINES * (pg_cur >= 0 ? pg_cur : pg_double ? pg_draw : 0)) : 0, c = fd_bpp == 8 ? c8_16(v) : v;
                const unsigned r = c >> 5 & 31, g = c >> 10 & 31, b = c & 31; uint8_t *const o = span_run + 3 * i;
                o[0] = (uint8_t)(b << 3 | b >> 2); o[1] = (uint8_t)(g << 3 | g >> 2); o[2] = (uint8_t)(r << 3 | r >> 2);
            }
            pack_store(a + (uint32_t)j * (uint32_t)w * 3u, span_run, 3 * w);
        }
        return;
    }
    if (!pk_made) pack_table();
    const uint8_t *const t = mem_ptr(PACK_MEM);
    const int page = pg_cur >= 0 ? pg_cur : pg_double ? pg_draw : 0;
    const bool colours = fd_bpp >= 8 && t;
    const uint8_t blank = 0;
    for (int j = 0; j < h; j++) {
        uint8_t *const row = span_run;
        const int8_t *const by = bayer + 4 * (j & 3);
        const int yy = y + j;
        for (int i = 0; i < w; i++) {
            const int xx = x + i;
            if (xx < 0 || yy < 0 || xx >= imgw || yy >= imgh) { row[i] = blank; continue; }
            const unsigned v = wget_raw(xx, yy + PAGE_LINES * page);
            if (!colours) { row[i] = (uint8_t)v; continue; }
            const unsigned c = (fd_bpp == 8 ? c8_16(v) : v) & 0x7FFF;
            const unsigned c4 = c >> 11 << 8 | (c >> 6 & 15) << 4 | (c >> 1 & 15);
            const unsigned near = t[c4], nc = pk_col[near & 15];
            if ((nc >> 11 << 8 | (nc >> 6 & 15) << 4 | (nc >> 1 & 15)) == c4) { row[i] = (uint8_t)near; continue; }   // one of its own: solid
            const int d = by[i & 3] * dith;     // (in 1/256 of a step of 31, 15 x 64 being 3.75 steps)
            int g = ((int)(c >> 10 & 31) * 256 + d + 256) >> 9, r = ((int)(c >> 5 & 31) * 256 + d + 256) >> 9, b = ((int)(c & 31) * 256 + d + 256) >> 9;
            if (g < 0) g = 0; else if (g > 15) g = 15;
            if (r < 0) r = 0; else if (r > 15) r = 15;
            if (b < 0) b = 0; else if (b > 15) b = 15;
            row[i] = t[g << 8 | r << 4 | b];
        }
        const int n = pack_row(row, w, fmt);
        pack_store(a + (uint32_t)j * (uint32_t)n, row, n);
    }
}

static void ext_reset(void) { spr_reset(); model_reset(); texs_reset(); m_row = -1; m_sm_n = 0; overlays_off(); ov_taken = 0; memset(ov_own, 0, sizeof ov_own); sf_mode = 0; pack_reset(); w2_reset(); wt_reset(); rt_reset(); cpcbus_cancel(); }

// ---------------------------------------------------------------- the USB console (core 0)
void copro_debug(copro_debug_t *d) {
    d->queued = (cmdq_w - cmdq_r) & (CMDQ_SIZE - 1);
    d->results = resq_w - resq_r;
    d->status = (uint8_t)(staged_status < 0 ? 0 : staged_status);
    d->format = out_format;
    d->executing = executing != 0;
}

// ---------------------------------------------------------------- core 0: run one command
// ---------------------------------------------------------------- the maths engine (VMATH)
// Vectors, matrices, quaternions and geometry, in double precision, on BASIC's own numbers
// (copro.h VM_*). The inputs are 5-byte CPC reals; so are the results, except a one-number
// result asked for as an integer (fn b7) and MPROJ's screen points.
#define VM_PI  3.14159265358979323846
#define VM_DEG (VM_PI / 180.0)

static uint32_t UB_NOLIB UB_HOT(vmath_inputs)(int fn, int d, uint32_t n) {
    if (d < 2 || d > 4) d = 3;
    switch (fn) {
    case VM_VADD: case VM_VSUB: case VM_VMUL: case VM_VDOT: case VM_VCROSS: case VM_VREFL:
    case VM_VDIST: case VM_VANGLE: case VM_VPROJ: case VM_VMIN: case VM_VMAX: return 2u * (uint32_t)d;
    case VM_VSCALE: return (uint32_t)d + 1u;
    case VM_VLEN: case VM_VNORM: return (uint32_t)d;
    case VM_VLERP: return 2u * (uint32_t)d + 1u;
    case VM_MIDENT: return 0;
    case VM_MROT: return 2;
    case VM_MMUL: return 32;
    case VM_MTRANS: case VM_MSCALE: case VM_MEULER: case VM_QEULER: return 3;
    case VM_MPERSP: case VM_MROTV: case VM_QAXIS: case VM_QMAT: case VM_QCONJ: return 4;
    case VM_MLOOK: case VM_QSLERP: case VM_PLANE: case VM_TRINORM: return 9;
    case VM_MINV: case VM_MTRANSP: case VM_MDET: return 16;
    case VM_MXFORM: return 16u + (uint32_t)d;
    case VM_MXFORMN: return n > 1000 ? 0 : 16u + n * (uint32_t)d;
    case VM_MPROJ: return n > 1000 ? 0 : 18u + n * 3u;
    case VM_MORTHO: return 6;
    case VM_MXDIR: return 19;
    case VM_QMUL: case VM_SPHHIT: return 8;
    case VM_QROT: case VM_PDIST: return 7;
    case VM_RAYPLANE: case VM_BARY: return 12;
    case VM_RAYTRI: return 15;
    case VM_RAYSPH: return 10;
    case VM_BOXHIT: return 4u * (uint32_t)d;
    case VM_ATAN2: case VM_HYPOT: case VM_FMOD: return 2;
    case VM_ASIN: case VM_ACOS: return 1;
    case VM_CLAMP: case VM_SMOOTH: case VM_LERP: case VM_WRAP: return 3;
    default: return 0;
    }
}

// a 5-byte CPC real: mantissa 4 bytes LE (0.1xxx, the sign in bit 31), exponent + 128
static double UB_NOLIB UB_HOT(rd_real)(void) {
    copro_work.reals++;
    const uint32_t m = a32();
    const uint8_t e = a8();
    if (e == 0) return 0.0;
    // 0.1mmm x 2^(e-128) is IEEE 1.mmm x 2^(e-129): the bits put together, exactly (no ldexp)
    union { double d; uint64_t u; } v;
    v.u = (uint64_t)(m >> 31) << 63 | (uint64_t)(e + 894u) << 52 | (uint64_t)(m & 0x7FFFFFFFu) << 21;
    return v.d;
}

// floor(v), exactly, from its bits (the library's is in flash; going through an integer costs
// four double-routine calls): checked against floor on 25 million values (scratch/t/floortest.c)
static inline double UB_HOT(floor_x)(double v) {
    union { double d; uint64_t u; } x = { v };
    const int e = (int)(x.u >> 52 & 0x7FF) - 1023;
    if (e >= 52) return v;                          // whole already (and infinities)
    if (e < 0) {                                    // |v| < 1: 0 for 0 <= v < 1, -1 below (-0 stays)
        if (x.u >> 63) return (x.u << 1) == 0 ? v : -1.0;
        return 0.0;
    }
    const uint64_t m = 0x000FFFFFFFFFFFFFull >> e;  // v's fraction bits
    if ((x.u & m) == 0) return v;
    if (x.u >> 63) x.u += m;                        // negative: away from zero (a carry moves the exponent)
    x.u &= ~m;
    return x.d;
}

static bool vm_int;                             // one-number results as BASIC integers
static void UB_NOLIB UB_HOT(vout_real)(double v) {               // a result as a CPC real
    copro_work.reals++;
    if (isnan(v)) { flags |= COPRO_ST_DIV0; v = 0.0; }
    if (isinf(v)) { flags |= COPRO_ST_OVF; v = v > 0 ? 1.7e38 : -1.7e38; }
    const uint8_t f = out_format;
    out_format = COPRO_FMT_REAL;
    res_real_d(v);
    out_format = f;
}
static void UB_NOLIB vout_int(double v) {                // a BASIC integer, rounded as BASIC rounds
    copro_work.reals++;
    if (isnan(v)) { flags |= COPRO_ST_DIV0; v = 0.0; }
    double r = v >= 0 ? floor_x(v + 0.5) : -floor_x(-v + 0.5);
    if (r > 32767.0) { r = 32767.0; flags |= COPRO_ST_OVF; }
    if (r < -32768.0) { r = -32768.0; flags |= COPRO_ST_OVF; }
    res16((uint16_t)(int16_t)r);
}
static void UB_NOLIB UB_HOT(vout1)(double v) { if (vm_int) vout_int(v); else vout_real(v); }
static void UB_NOLIB UB_HOT(voutn)(const double *v, int n) { for (int i = 0; i < n; i++) vout_real(v[i]); }
static void UB_NOLIB UB_HOT(vin)(double *v, int n) { for (int i = 0; i < n; i++) v[i] = rd_real(); }

static double UB_NOLIB UB_HOT(v_dot)(const double *a, const double *b, int d) { double s = 0; for (int i = 0; i < d; i++) s += a[i] * b[i]; return s; }
static void UB_NOLIB UB_HOT(v_cross)(const double *a, const double *b, double *r) {
    const double x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    r[0] = x; r[1] = y; r[2] = z;
}
static void UB_NOLIB UB_HOT(v_sub)(const double *a, const double *b, double *r, int d) { for (int i = 0; i < d; i++) r[i] = a[i] - b[i]; }
// length 1; false (and DIV0, zeros) for a zero vector
static bool UB_NOLIB UB_HOT(v_norm)(const double *a, double *r, int d) {
    const double l = sqrt(v_dot(a, a, d));
    if (l == 0.0) { for (int i = 0; i < d; i++) r[i] = 0.0; flags |= COPRO_ST_DIV0; return false; }
    for (int i = 0; i < d; i++) r[i] = a[i] / l;
    return true;
}

static void UB_NOLIB UB_HOT(m_ident)(double *m) { for (int i = 0; i < 16; i++) m[i] = (i % 5 == 0) ? 1.0 : 0.0; }
static void UB_NOLIB UB_3D(m_mul)(const double *a, const double *b, double *r) {
    double t[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double s = 0;
            for (int k = 0; k < 4; k++) s += a[i * 4 + k] * b[k * 4 + j];
            t[i * 4 + j] = s;
        }
    for (int i = 0; i < 16; i++) r[i] = t[i];
}
static void UB_NOLIB UB_HOT(m_rot)(int axis, double deg, double *m) {
    const double c = cos(deg * VM_DEG), s = sin(deg * VM_DEG);
    m_ident(m);
    if (axis == 0) { m[5] = c; m[6] = -s; m[9] = s; m[10] = c; }
    else if (axis == 1) { m[0] = c; m[2] = s; m[8] = -s; m[10] = c; }
    else { m[0] = c; m[1] = -s; m[4] = s; m[5] = c; }
}
static void UB_NOLIB UB_HOT(m_rotv)(const double *axis, double deg, double *m) {
    double a[3];
    m_ident(m);
    if (!v_norm(axis, a, 3)) return;
    const double c = cos(deg * VM_DEG), s = sin(deg * VM_DEG), t = 1.0 - c, x = a[0], y = a[1], z = a[2];
    m[0] = t * x * x + c;     m[1] = t * x * y - s * z; m[2] = t * x * z + s * y;
    m[4] = t * x * y + s * z; m[5] = t * y * y + c;     m[6] = t * y * z - s * x;
    m[8] = t * x * z - s * y; m[9] = t * y * z + s * x; m[10] = t * z * z + c;
}
static void UB_NOLIB UB_HOT(m_euler)(double ax, double ay, double az, double *m) {   // about x, then y, then z
    double rx[16], ry[16], rz[16];
    m_rot(0, ax, rx); m_rot(1, ay, ry); m_rot(2, az, rz);
    m_mul(ry, rx, m); m_mul(rz, m, m);
}
// Gauss-Jordan with partial pivoting: false for a matrix with no inverse
static bool UB_NOLIB UB_HOT(m_inv)(const double *a, double *r) {
    double t[16];
    for (int i = 0; i < 16; i++) t[i] = a[i];
    m_ident(r);
    double big = 0;
    for (int i = 0; i < 16; i++) if (fabs(a[i]) > big) big = fabs(a[i]);
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int i = c + 1; i < 4; i++) if (fabs(t[i * 4 + c]) > fabs(t[p * 4 + c])) p = i;
        if (fabs(t[p * 4 + c]) <= 1e-12 * (big > 0 ? big : 1)) return false;
        if (p != c) for (int j = 0; j < 4; j++) {
            double x = t[c * 4 + j]; t[c * 4 + j] = t[p * 4 + j]; t[p * 4 + j] = x;
            x = r[c * 4 + j]; r[c * 4 + j] = r[p * 4 + j]; r[p * 4 + j] = x;
        }
        const double k = 1.0 / t[c * 4 + c];
        for (int j = 0; j < 4; j++) { t[c * 4 + j] *= k; r[c * 4 + j] *= k; }
        for (int i = 0; i < 4; i++) {
            if (i == c) continue;
            const double f = t[i * 4 + c];
            if (f == 0.0) continue;
            for (int j = 0; j < 4; j++) { t[i * 4 + j] -= f * t[c * 4 + j]; r[i * 4 + j] -= f * r[c * 4 + j]; }
        }
    }
    return true;
}
static double UB_NOLIB UB_HOT(m_det)(const double *a) {
    double t[16], d = 1.0;
    for (int i = 0; i < 16; i++) t[i] = a[i];
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int i = c + 1; i < 4; i++) if (fabs(t[i * 4 + c]) > fabs(t[p * 4 + c])) p = i;
        if (t[p * 4 + c] == 0.0) return 0.0;
        if (p != c) { for (int j = 0; j < 4; j++) { const double x = t[c * 4 + j]; t[c * 4 + j] = t[p * 4 + j]; t[p * 4 + j] = x; } d = -d; }
        d *= t[c * 4 + c];
        for (int i = c + 1; i < 4; i++) {
            const double f = t[i * 4 + c] / t[c * 4 + c];
            for (int j = c; j < 4; j++) t[i * 4 + j] -= f * t[c * 4 + j];
        }
    }
    return d;
}
// p (x y z w) through m
static void UB_NOLIB UB_3D(m_apply)(const double *m, const double *p, double *r) {
    for (int i = 0; i < 4; i++) r[i] = m[i * 4] * p[0] + m[i * 4 + 1] * p[1] + m[i * 4 + 2] * p[2] + m[i * 4 + 3] * p[3];
}
// a point of d numbers through m: d 2/3 with w = 1 and divided by w after; d 4 as it is
static void UB_NOLIB m_point(const double *m, const double *in, int d, double *out) {
    double p[4] = { in[0], in[1], d > 2 ? in[2] : 0.0, d > 3 ? in[3] : 1.0 }, r[4];
    m_apply(m, p, r);
    if (d < 4) {
        if (r[3] == 0.0) flags |= COPRO_ST_DIV0;
        else if (r[3] != 1.0) for (int i = 0; i < 3; i++) r[i] /= r[3];
    }
    for (int i = 0; i < d; i++) out[i] = r[i];
}

// quaternions: x y z w
static void UB_NOLIB UB_3D(q_mul)(const double *a, const double *b, double *r) {
    const double x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    const double y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    const double z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    const double w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    r[0] = x; r[1] = y; r[2] = z; r[3] = w;
}
static void UB_NOLIB q_axis(const double *axis, double deg, double *q) {
    double a[3];
    if (!v_norm(axis, a, 3)) { q[0] = q[1] = q[2] = 0.0; q[3] = 1.0; return; }
    const double h = deg * VM_DEG / 2.0, s = sin(h);
    q[0] = a[0] * s; q[1] = a[1] * s; q[2] = a[2] * s; q[3] = cos(h);
}
static void UB_NOLIB q_mat(const double *q0, double *m) {
    double q[4];
    m_ident(m);
    if (!v_norm(q0, q, 4)) return;
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - z * w);     m[2] = 2 * (x * z + y * w);
    m[4] = 2 * (x * y + z * w);     m[5] = 1 - 2 * (x * x + z * z); m[6] = 2 * (y * z - x * w);
    m[8] = 2 * (x * z - y * w);     m[9] = 2 * (y * z + x * w);     m[10] = 1 - 2 * (x * x + y * y);
}
static void UB_NOLIB UB_HOT(q_euler)(double ax, double ay, double az, double *q) {   // about x, then y, then z
    static const double X[3] = { 1, 0, 0 }, Y[3] = { 0, 1, 0 }, Z[3] = { 0, 0, 1 };
    double qx[4], qy[4], qz[4];
    q_axis(X, ax, qx); q_axis(Y, ay, qy); q_axis(Z, az, qz);
    q_mul(qy, qx, q); q_mul(qz, q, q);
}
static void UB_NOLIB UB_HOT(q_slerp)(const double *a0, const double *b0, double t, double *r) {
    double a[4], b[4];
    if (!v_norm(a0, a, 4) || !v_norm(b0, b, 4)) { for (int i = 0; i < 4; i++) r[i] = 0.0; return; }
    double c = v_dot(a, b, 4);
    if (c < 0) { for (int i = 0; i < 4; i++) b[i] = -b[i]; c = -c; }
    double ka, kb;
    if (c > 0.9995) { ka = 1.0 - t; kb = t; }   // nearly the same: a straight line, made length 1
    else { const double th = acos(c), s = sin(th); ka = sin((1.0 - t) * th) / s; kb = sin(t * th) / s; }
    double q[4];
    for (int i = 0; i < 4; i++) q[i] = ka * a[i] + kb * b[i];
    v_norm(q, r, 4);
}

static void UB_NOLIB vmath_run(int fn, int d, uint32_t n) {   // (from flash: 26K of SRAM for the 3D world; the maths engine is not per-dot work)
    if (d < 2 || d > 4) d = 3;
    double a[24], b[8], m[16], r[16];
    switch (fn) {
    case VM_VADD: case VM_VSUB: case VM_VMUL: case VM_VMIN: case VM_VMAX:
        vin(a, d); vin(b, d);
        for (int i = 0; i < d; i++)
            r[i] = fn == VM_VADD ? a[i] + b[i] : fn == VM_VSUB ? a[i] - b[i] : fn == VM_VMUL ? a[i] * b[i]
                 : fn == VM_VMIN ? (a[i] < b[i] ? a[i] : b[i]) : (a[i] > b[i] ? a[i] : b[i]);
        voutn(r, d);
        break;
    case VM_VSCALE: { vin(a, d); const double s = rd_real(); for (int i = 0; i < d; i++) r[i] = a[i] * s; voutn(r, d); break; }
    case VM_VDOT: vin(a, d); vin(b, d); vout1(v_dot(a, b, d)); break;
    case VM_VCROSS:
        vin(a, d); vin(b, d);
        if (d == 2) { vout1(a[0] * b[1] - a[1] * b[0]); break; }
        v_cross(a, b, r); r[3] = 0.0;
        voutn(r, d);
        break;
    case VM_VLEN: vin(a, d); vout1(sqrt(v_dot(a, a, d))); break;
    case VM_VNORM: vin(a, d); v_norm(a, r, d); voutn(r, d); break;
    case VM_VLERP: { vin(a, d); vin(b, d); const double t = rd_real(); for (int i = 0; i < d; i++) r[i] = a[i] + (b[i] - a[i]) * t; voutn(r, d); break; }
    case VM_VREFL: { vin(a, d); vin(b, d); const double k = 2.0 * v_dot(a, b, d); for (int i = 0; i < d; i++) r[i] = a[i] - k * b[i]; voutn(r, d); break; }
    case VM_VDIST: vin(a, d); vin(b, d); v_sub(a, b, r, d); vout1(sqrt(v_dot(r, r, d))); break;
    case VM_VANGLE: {
        vin(a, d); vin(b, d);
        const double l = sqrt(v_dot(a, a, d) * v_dot(b, b, d));
        if (l == 0.0) { flags |= COPRO_ST_DIV0; vout1(0.0); break; }
        double c = v_dot(a, b, d) / l;
        c = c > 1.0 ? 1.0 : c < -1.0 ? -1.0 : c;
        vout1(acos(c) / VM_DEG);
        break;
    }
    case VM_VPROJ: {
        vin(a, d); vin(b, d);
        const double bb = v_dot(b, b, d);
        if (bb == 0.0) { flags |= COPRO_ST_DIV0; for (int i = 0; i < d; i++) r[i] = 0.0; }
        else { const double k = v_dot(a, b, d) / bb; for (int i = 0; i < d; i++) r[i] = b[i] * k; }
        voutn(r, d);
        break;
    }
    case VM_MIDENT: m_ident(m); voutn(m, 16); break;
    case VM_MROT: { const double ax = rd_real(), ang = rd_real(); const int k = (int)ax;
        if (k < 0 || k > 2 || (double)k != ax) { flags |= COPRO_ST_OVF; m_ident(m); } else m_rot(k, ang, m);
        voutn(m, 16); break; }
    case VM_MMUL: vin(a, 16); vin(m, 16); m_mul(a, m, r); voutn(r, 16); break;
    case VM_MTRANS: vin(a, 3); m_ident(m); m[3] = a[0]; m[7] = a[1]; m[11] = a[2]; voutn(m, 16); break;
    case VM_MSCALE: vin(a, 3); m_ident(m); m[0] = a[0]; m[5] = a[1]; m[10] = a[2]; voutn(m, 16); break;
    case VM_MEULER: vin(a, 3); m_euler(a[0], a[1], a[2], m); voutn(m, 16); break;
    case VM_MROTV: vin(a, 4); m_rotv(a, a[3], m); voutn(m, 16); break;
    case VM_MPERSP: {
        vin(a, 4);                              // fov aspect near far
        const double t = tan(a[0] * VM_DEG / 2.0);
        for (int i = 0; i < 16; i++) m[i] = 0.0;
        if (t == 0.0 || a[1] == 0.0 || a[2] == a[3]) { flags |= COPRO_ST_DIV0; m_ident(m); }
        else {
            const double f = 1.0 / t;
            m[0] = f / a[1]; m[5] = f;
            m[10] = (a[3] + a[2]) / (a[2] - a[3]); m[11] = 2.0 * a[3] * a[2] / (a[2] - a[3]);
            m[14] = -1.0;
        }
        voutn(m, 16);
        break;
    }
    case VM_MORTHO: {
        vin(a, 6);                              // left right bottom top near far
        m_ident(m);
        if (a[1] == a[0] || a[3] == a[2] || a[5] == a[4]) flags |= COPRO_ST_DIV0;
        else {
            m[0] = 2.0 / (a[1] - a[0]); m[3] = -(a[1] + a[0]) / (a[1] - a[0]);
            m[5] = 2.0 / (a[3] - a[2]); m[7] = -(a[3] + a[2]) / (a[3] - a[2]);
            m[10] = -2.0 / (a[5] - a[4]); m[11] = -(a[5] + a[4]) / (a[5] - a[4]);
        }
        voutn(m, 16);
        break;
    }
    case VM_MLOOK: {
        vin(a, 9);                              // eye target up
        double f[3], s[3], u[3], t[3];
        m_ident(m);
        v_sub(a + 3, a, t, 3);
        if (v_norm(t, f, 3)) {
            v_cross(f, a + 6, t);
            if (v_norm(t, s, 3)) {
                v_cross(s, f, u);
                for (int i = 0; i < 3; i++) { m[i] = s[i]; m[4 + i] = u[i]; m[8 + i] = -f[i]; }
                m[3] = -v_dot(s, a, 3); m[7] = -v_dot(u, a, 3); m[11] = v_dot(f, a, 3);
            }
        }
        voutn(m, 16);
        break;
    }
    case VM_MINV: vin(a, 16); if (!m_inv(a, r)) { flags |= COPRO_ST_DIV0; m_ident(r); } voutn(r, 16); break;
    case VM_MTRANSP: vin(a, 16); for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) r[j * 4 + i] = a[i * 4 + j]; voutn(r, 16); break;
    case VM_MDET: vin(a, 16); vout1(m_det(a)); break;
    case VM_MXFORM: vin(m, 16); vin(a, d); m_point(m, a, d, r); voutn(r, d); break;
    case VM_MXFORMN: {
        vin(m, 16);
        const bool fits = n * (uint32_t)d <= 200;
        if (!fits) flags |= COPRO_ST_OVF;
        for (uint32_t i = 0; i < n; i++) { vin(a, d); if (fits) { m_point(m, a, d, r); voutn(r, d); } }
        break;
    }
    case VM_MPROJ: {
        vin(m, 16);
        const double w = rd_real(), h = rd_real();
        const bool fits = n <= 250;
        if (!fits) flags |= COPRO_ST_OVF;
        for (uint32_t i = 0; i < n; i++) {
            vin(a, 3);
            if (!fits) continue;
            const double p[4] = { a[0], a[1], a[2], 1.0 };
            m_apply(m, p, r);
            if (r[3] <= 1e-9) { res16(0x8000); res16(0x8000); continue; }   // behind the eye
            vout_int((r[0] / r[3] + 1.0) * 0.5 * (w - 1.0));
            vout_int((1.0 - r[1] / r[3]) * 0.5 * (h - 1.0));
        }
        break;
    }
    case VM_MXDIR: {
        vin(m, 16); vin(a, 3);
        for (int i = 0; i < 3; i++) r[i] = m[i * 4] * a[0] + m[i * 4 + 1] * a[1] + m[i * 4 + 2] * a[2];
        voutn(r, 3);
        break;
    }
    case VM_QAXIS: vin(a, 4); q_axis(a, a[3], r); voutn(r, 4); break;
    case VM_QMUL: vin(a, 4); vin(b, 4); q_mul(a, b, r); voutn(r, 4); break;
    case VM_QSLERP: { vin(a, 4); vin(b, 4); const double t = rd_real(); q_slerp(a, b, t, r); voutn(r, 4); break; }
    case VM_QMAT: vin(a, 4); q_mat(a, m); voutn(m, 16); break;
    case VM_QROT: {
        vin(a, 4); vin(b, 3);
        q_mat(a, m);
        for (int i = 0; i < 3; i++) r[i] = m[i * 4] * b[0] + m[i * 4 + 1] * b[1] + m[i * 4 + 2] * b[2];
        voutn(r, 3);
        break;
    }
    case VM_QCONJ: vin(a, 4); r[0] = -a[0]; r[1] = -a[1]; r[2] = -a[2]; r[3] = a[3]; voutn(r, 4); break;
    case VM_QEULER: vin(a, 3); q_euler(a[0], a[1], a[2], r); voutn(r, 4); break;
    case VM_RAYPLANE: {
        vin(a, 12);                             // o dir p n
        const double den = v_dot(a + 3, a + 9, 3);
        if (fabs(den) < 1e-12) { flags |= COPRO_ST_DIV0; vout1(0.0); break; }
        double t[3];
        v_sub(a + 6, a, t, 3);
        vout1(v_dot(t, a + 9, 3) / den);
        break;
    }
    case VM_RAYTRI: {                           // Moller-Trumbore
        vin(a, 15);                             // o dir a b c
        const double *o = a, *dir = a + 3, *p0 = a + 6;
        double e1[3], e2[3], h[3], s[3], q[3];
        v_sub(a + 9, p0, e1, 3); v_sub(a + 12, p0, e2, 3);
        v_cross(dir, e2, h);
        const double det = v_dot(e1, h, 3);
        r[0] = -1.0; r[1] = r[2] = 0.0;
        if (fabs(det) > 1e-12) {
            const double f = 1.0 / det;
            v_sub(o, p0, s, 3);
            const double u = f * v_dot(s, h, 3);
            v_cross(s, e1, q);
            const double v = f * v_dot(dir, q, 3), t = f * v_dot(e2, q, 3);
            if (u >= 0 && u <= 1 && v >= 0 && u + v <= 1 && t >= 0) { r[0] = t; r[1] = u; r[2] = v; }
        }
        voutn(r, 3);
        break;
    }
    case VM_RAYSPH: {
        vin(a, 10);                             // o dir c r
        double L[3];
        v_sub(a, a + 6, L, 3);
        const double qa = v_dot(a + 3, a + 3, 3), qb = 2.0 * v_dot(a + 3, L, 3), qc = v_dot(L, L, 3) - a[9] * a[9];
        if (qa == 0.0) { flags |= COPRO_ST_DIV0; vout1(-1.0); break; }
        const double disc = qb * qb - 4.0 * qa * qc;
        double t = -1.0;
        if (disc >= 0) {
            const double sq = sqrt(disc), t0 = (-qb - sq) / (2.0 * qa), t1 = (-qb + sq) / (2.0 * qa);
            t = t0 >= 0 ? t0 : t1 >= 0 ? t1 : -1.0;
        }
        vout1(t);
        break;
    }
    case VM_PLANE: case VM_TRINORM: {
        vin(a, 9);
        double e1[3], e2[3], c[3];
        v_sub(a + 3, a, e1, 3); v_sub(a + 6, a, e2, 3);
        v_cross(e1, e2, c);
        v_norm(c, r, 3);
        if (fn == VM_PLANE) { r[3] = v_dot(r, a, 3); voutn(r, 4); }
        else voutn(r, 3);
        break;
    }
    case VM_BARY: {
        vin(a, 12);                             // p a b c
        double v0[3], v1[3], v2[3];
        v_sub(a + 6, a + 3, v0, 3); v_sub(a + 9, a + 3, v1, 3); v_sub(a, a + 3, v2, 3);
        const double d00 = v_dot(v0, v0, 3), d01 = v_dot(v0, v1, 3), d11 = v_dot(v1, v1, 3);
        const double d20 = v_dot(v2, v0, 3), d21 = v_dot(v2, v1, 3), den = d00 * d11 - d01 * d01;
        if (den == 0.0) { flags |= COPRO_ST_DIV0; r[0] = r[1] = r[2] = 0.0; }
        else { r[1] = (d11 * d20 - d01 * d21) / den; r[2] = (d00 * d21 - d01 * d20) / den; r[0] = 1.0 - r[1] - r[2]; }
        voutn(r, 3);
        break;
    }
    case VM_PDIST: {
        vin(a, 7);                              // p nx ny nz d
        const double l = sqrt(v_dot(a + 3, a + 3, 3));
        if (l == 0.0) { flags |= COPRO_ST_DIV0; vout1(0.0); break; }
        vout1((v_dot(a, a + 3, 3) - a[6]) / l);
        break;
    }
    case VM_SPHHIT: {
        vin(a, 8);                              // c1 r1 c2 r2
        double t[3];
        v_sub(a, a + 4, t, 3);
        const double rr = a[3] + a[7];
        vout1(v_dot(t, t, 3) <= rr * rr ? 1.0 : 0.0);
        break;
    }
    case VM_BOXHIT: {
        vin(a, 4 * d);                          // min1 max1 min2 max2
        bool hit = true;
        for (int i = 0; i < d; i++) if (a[i] > a[3 * d + i] || a[2 * d + i] > a[d + i]) hit = false;
        vout1(hit ? 1.0 : 0.0);
        break;
    }
    case VM_ATAN2: { const double y = rd_real(), x = rd_real(); vout1((x == 0.0 && y == 0.0) ? 0.0 : atan2(y, x) / VM_DEG); break; }
    case VM_ASIN: case VM_ACOS: {
        double s = rd_real();
        if (s > 1.0) { s = 1.0; flags |= COPRO_ST_OVF; }
        if (s < -1.0) { s = -1.0; flags |= COPRO_ST_OVF; }
        vout1((fn == VM_ASIN ? asin(s) : acos(s)) / VM_DEG);
        break;
    }
    case VM_HYPOT: { const double x = rd_real(), y = rd_real(); vout1(sqrt(x * x + y * y)); break; }
    case VM_CLAMP: { const double x = rd_real(); double lo = rd_real(), hi = rd_real();
        if (lo > hi) { const double t = lo; lo = hi; hi = t; }
        vout1(x < lo ? lo : x > hi ? hi : x); break; }
    case VM_SMOOTH: {
        const double e0 = rd_real(), e1 = rd_real(), x = rd_real();
        double t;
        if (e1 == e0) t = x < e0 ? 0.0 : 1.0;
        else { t = (x - e0) / (e1 - e0); t = t < 0 ? 0 : t > 1 ? 1 : t; t = t * t * (3.0 - 2.0 * t); }
        vout1(t);
        break;
    }
    case VM_LERP: { const double x = rd_real(), y = rd_real(), t = rd_real(); vout1(x + (y - x) * t); break; }
    case VM_FMOD: { const double x = rd_real(), y = rd_real();
        if (y == 0.0) { flags |= COPRO_ST_DIV0; vout1(0.0); } else vout1(fmod(x, y)); break; }
    case VM_WRAP: {
        const double x = rd_real(), lo = rd_real(), hi = rd_real(), w = hi - lo;
        if (w <= 0.0) { flags |= COPRO_ST_DIV0; vout1(x); break; }
        double v = fmod(x - lo, w);
        if (v < 0) v += w;
        vout1(lo + v);
        break;
    }
    default: break;                             // unknown: its inputs are skipped, no result
    }
}

// The small, frequent commands and v7's integer and 16.16 maths, in SRAM: execute (41K) is in
// flash, and where in the flash cache each of its cases lands moves with every build (a case
// could take a miss or two each time, about 0.3 us each). false: not one of these.
static const uint8_t is_quick[256] UB_HOTDATA = {   // 1: exec_quick's commands; 2: light ones (nothing of the 3D part, engine.h: checked by tools/light_ops.py); 0: the rest
    [CMD_ATAN2] = 1,
    [CMD_CLAMP16] = 1,
    [CMD_COS] = 1,
    [CMD_DIV16] = 1,
    [CMD_FP_ABS] = 1,
    [CMD_FP_CEIL] = 1,
    [CMD_FP_DIV] = 1,
    [CMD_FP_FLOOR] = 1,
    [CMD_FP_FRAC] = 1,
    [CMD_FP_FROM_INT] = 1,
    [CMD_FP_MAX] = 1,
    [CMD_FP_MIN] = 1,
    [CMD_FP_MUL] = 1,
    [CMD_FP_ROUND] = 1,
    [CMD_FP_SQRT] = 1,
    [CMD_LERP] = 1,
    [CMD_MAT_IDENTITY] = 1,
    [CMD_MAT_MUL] = 1,
    [CMD_MAT_ROTX] = 1,
    [CMD_MAT_ROTY] = 1,
    [CMD_MAT_ROTZ] = 1,
    [CMD_MAT_SCALE] = 1,
    [CMD_MAT_TRANSFORM] = 1,
    [CMD_MAT_TRANSLATE] = 1,
    [CMD_MUL16] = 1,
    [CMD_MUL16S] = 1,
    [CMD_MUL32] = 1,
    [CMD_NOP] = 1,
    [CMD_PERSPECTIVE] = 1,
    [CMD_SET_FORMAT] = 1,
    [CMD_SET_VIEWPORT] = 1,
    [CMD_SIN] = 1,
    [CMD_SQRT32] = 1,
    [CMD_VEC_ADD] = 1,
    [CMD_VEC_CROSS] = 1,
    [CMD_VEC_DOT] = 1,
    [CMD_VEC_LEN] = 1,
    [CMD_VEC_NORMALIZE] = 1,
    [CMD_VEC_REFLECT] = 1,
    [CMD_VEC_SCALE] = 1,
    [CMD_VERSION] = 1,
    [CMD_HELP] = 2, [CMD_TEX_SIZE] = 2, [CMD_SET_VGA_MODE] = 2, [CMD_SCREEN] = 2, [CMD_HDMI] = 2, [CMD_CONFIG] = 2,
    [CMD_CONFIG_GET] = 2, [CMD_GFX_GET] = 2, [CMD_CPC_POKE] = 2, [CMD_CPC_FILL] = 2, [CMD_CPC_PIXEL_M0] = 2,
    [CMD_CPC_PIXEL_M1] = 2, [CMD_CPC_PIXEL_M2] = 2, [CMD_CPC_LINE] = 2, [CMD_CPC_RECT_FILL] = 2,
    [CMD_CPC_SCROLL_HW] = 2, [CMD_GFX_FILL] = 2, [CMD_GFX_CLS] = 2, [CMD_GFX_BLIT] = 2, [CMD_GFX_SCROLL] = 2,
    [CMD_GFX_LINE] = 2, [CMD_GFX_PIXEL] = 2, [CMD_GFX_RECT] = 2, [CMD_GFX_CIRCLE] = 2, [CMD_GFX_CIRCLE_FILL] = 2,
    [CMD_GFX_SPRITE] = 2, [CMD_GFX_HLINE] = 2, [CMD_GFX_VLINE] = 2, [CMD_FONT_WRITE] = 2, [CMD_FONT_SAVE] = 2,
    [CMD_GTEXT] = 2, [CMD_CTEXT] = 2, [CMD_SPR_DEF] = 2, [CMD_SPR_ROW] = 2, [CMD_SPR_MAP] = 2, [CMD_SPR_GRAB] = 2,
    [CMD_SPR_PUT] = 2, [CMD_FRACTAL_RESET] = 2, [CMD_FRACTAL_SET] = 2, [CMD_FRACTAL_VIEW] = 2,
    [CMD_FRACTAL_PALETTE] = 2, [CMD_FRACTAL_ZOOM] = 2, [CMD_FRACTAL_DRAW] = 2, [CMD_SURFACE] = 2, [CMD_OVERLAY] = 2,
    [CMD_OVERLAY_NEW] = 2, [CMD_OVERLAY_OPEN] = 2, [CMD_OVERLAY_FREE] = 2, [CMD_ENGINE] = 2, [CMD_OVERLAY_GET] = 2, [CMD_OVERLAY_OWNERS] = 2, [CMD_PACK_COLOURS] = 2,
    [CMD_FILM_OPEN] = 2, [CMD_FILM_DATA] = 2, [CMD_FILM_SHOW] = 2, [CMD_FILM_CTRL] = 2, [CMD_FILM_STATUS] = 2,
    [CMD_PROG_OPEN] = 2, [CMD_PROG_SHOW] = 2, [CMD_PROG_KEY] = 2, [CMD_PROG_STATUS] = 2, [CMD_PROG_CTRL] = 2, [CMD_PROG_PUT] = 2,
    [CMD_PICTURE_OPEN] = 2, [CMD_PICTURE_DATA] = 2, [CMD_PICTURE_DRAW] = 2, [CMD_PICTURE_CTRL] = 2, [CMD_PICTURE_STATUS] = 2,
    [CMD_IMAGE_PACK] = 2, [CMD_FRACTAL_IMAGE] = 2, [CMD_FRACTAL_SMOOTH] = 2, [CMD_FRACTAL_GET] = 2,
    [CMD_CANVAS_DIRTY] = 2, [CMD_CANVAS_TOUCH] = 2, [CMD_GFX_FLIP] = 2, [CMD_MODEL_DEF] = 2, [CMD_TEX_DEF] = 2,
    [CMD_TEX_GRAB] = 2, [CMD_MODEL_UV] = 2, [CMD_MODEL_FACES] = 2, [CMD_W_VERTS] = 2, [CMD_W_FACES] = 2,
    [CMD_W_CAMERA] = 2, [CMD_W_PROJECT] = 2, [CMD_W_RECOLOUR] = 2, [CMD_W_COLOURS] = 2, [CMD_W_PATH] = 2, [CMD_W_PCAMERA] = 2,
    [CMD_TEX_MIP] = 2, [CMD_TEX_ANIM] = 2, [CMD_TEX_SCROLL] = 2, [CMD_DRAW_MODE] = 2, [CMD_LIST_BEGIN] = 2,
    [CMD_LIST_END] = 2, [CMD_LIST_POKE] = 2, [CMD_W_OPTIONS] = 2, [CMD_W_TINT] = 2, [CMD_W_DECAL] = 2,
    [CMD_W_GRID] = 2, [CMD_RT_STOP] = 2, [CMD_RT_SPHERE] = 2, [CMD_RT_MATERIAL] = 2, [CMD_RT_CAMERA] = 2,
    [CMD_RT_LIGHT] = 2, [CMD_RT_DEFAULT] = 2, [CMD_RT_SCENE] = 2, [CMD_RT_PART] = 2, [CMD_RT_TARGET] = 2,
    [CMD_RT_PALETTE] = 2, [CMD_RT_PROGRESS] = 2, [CMD_RT_STATUS] = 2, [CMD_GFX_SCROLL_XY] = 2, [CMD_P_SHAPE] = 2,
    [CMD_P_NAMES] = 2, [CMD_P_FILL] = 2, [CMD_P_TEXT] = 2, [CMD_H_SHAPE] = 2, [CMD_CON_SET] = 2, [CMD_CON_CHAR] = 2,
    [CMD_CON_SCROLL] = 2, [CMD_CON_CLEAR] = 2, [CMD_CON_CURSOR] = 2, [CMD_MEM_WRITE] = 2, [CMD_SONG_SPACE] = 2,
    [CMD_SONG_PLAY] = 2, [CMD_INFLATE] = 2, [CMD_BUS_PUT] = 2, [CMD_BUS_GET] = 2, [CMD_BUS_FILL] = 2,
    [CMD_BUS_SHOW] = 2, [CMD_BUS_LOOK] = 2, [CMD_SONG_STOP] = 2, [CMD_SONG_STATUS] = 2, [CMD_MEM_READ] = 2,
};
// The pictures' commands (in flash: SRAM is short, and they are few)
static __attribute__((noinline)) void picture_command(uint8_t op) {
    switch (op) {
    case CMD_PICTURE_OPEN: { uint32_t v = a16(); v |= (uint32_t)a8() << 16; res8((uint8_t)pict_open(v)); break; }
    case CMD_PICTURE_DRAW: {
        pict_draw_t d;
        d.mode = a8();
        uint32_t a = a16(); a |= (uint32_t)a8() << 16;
        d.w = a16(); d.h = a16(); d.dx = s16(); d.dy = s16(); d.dw = a16(); d.dh = a16(); d.sx = s16(); d.sy = s16(); d.sw = a16(); d.sh = a16(); d.around = a16();
        const uint32_t size = (128u << ((d.mode + 1) / 2 & 7)) * (uint32_t)d.h;
        const bool ok = !(a & 3) && (a < 0x10000u ? d.mode == 2 && !(a & 255) && a + size <= 0x10000u : a >= 0x80000u && a + 0x40000u + size <= PICT_MEM - 0x10000u);
        d.lo = mem_ptr(a); d.hi = mem_ptr(a + 0x40000u);
        if (!ok || !pict_draw(&d)) flags |= COPRO_ST_OVF;
        break;
    }
    case CMD_PICTURE_CTRL: { const int n = a8(); uint32_t v = a16(); v |= (uint32_t)a8() << 16; pict_ctrl(n, v); break; }
    case CMD_PICTURE_STATUS: { uint8_t o[20]; pict_status(o); for (int i = 0; i < 20; i++) res8(o[i]); break; }
    default: {                                  // CMD_PICTURE_DATA
        uint32_t n = a16();
        while (n) {                             // (a piece: to the end of the picture's room, or of the queue)
            uint32_t m;
            uint8_t *const to = pict_room(&m);
            if (!m) { arg_at += n; if (pict_wants()) flags |= COPRO_ST_OVF; break; }
            if (m > n) m = n;
            const uint8_t *from = arg_src ? arg_src + arg_at : cmdq + (arg_at & (CMDQ_SIZE - 1));
            if (!arg_src && m > CMDQ_SIZE - (arg_at & (CMDQ_SIZE - 1))) m = CMDQ_SIZE - (arg_at & (CMDQ_SIZE - 1));
            memcpy(to, from, m);
            pict_put(m);
            arg_at += m; n -= m;
        }
        break;
    }
    }
}
// (-O2, not the file's -O3: 7K of SRAM, not 15K, and as quick on average; the most a command lost is 1.5 us)
static bool __attribute__((optimize("O2","no-tree-loop-distribute-patterns"))) UB_HOT(exec_quick)(uint8_t op) {
    switch (op) {
    case CMD_NOP: break;
    case CMD_VERSION: out_int(COPRO_VERSION_MAJOR, 1, false); out_int(COPRO_VERSION_MINOR, 1, false); break;
    case CMD_SET_FORMAT: { const uint8_t f = a8(); out_format = f <= COPRO_FMT_REAL ? f : COPRO_FMT_RAW; break; }
    case CMD_SET_VIEWPORT: vp_x = s16(); vp_y = s16(); vp_w = s16(); vp_h = s16(); break;

    // ---- integer
    case CMD_MUL16: { const int64_t a = a16(); const int64_t b = a16(); out_int(a * b, 4, false); break; }
    case CMD_MUL32: { const uint64_t a = a32(); const uint64_t b = a32();
        // RAW: 32 bits; a product over 32 bits is clamped with OVF (v7 kept the low 32)
        const uint64_t prod = a * b;
        if (out_format == COPRO_FMT_REAL) res_real(false, prod, 0);
        else out_int(prod > (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)prod, 4, false);
        break; }
    case CMD_DIV16: {
        const uint16_t n = a16(); const uint16_t d = a16();
        if (d == 0) { flags |= COPRO_ST_DIV0; out_int(0, 2, false); out_int(0, 2, false); }
        else { out_int(n / d, 2, false); out_int(n % d, 2, false); }
        break;
    }
    case CMD_SQRT32: out_int((int64_t)isqrt64(a32()), 2, false); break;
    case CMD_MUL16S: { const int64_t a = s16(); const int64_t b = s16(); out_int(a * b, 4, true); break; }

    // ---- trig and fixed point (16.16)
    case CMD_SIN: out_int(sin_table[a8()], 2, true); break;
    case CMD_COS: out_int(sin_table[(a8() + 64) & 0xFF], 2, true); break;
    case CMD_ATAN2: { const int16_t y = s16(); const int16_t x = s16(); out_int(iatan2(y, x), 1, false); break; }
    case CMD_FP_MUL: { const int64_t a = s32(); const int64_t b = s32(); out_fix(fmul(a, b)); break; }
    case CMD_FP_DIV: { const int64_t a = s32(); const int64_t b = s32(); out_fix(fdiv(a, b)); break; }
    case CMD_FP_SQRT: out_fix((int64_t)isqrt64((uint64_t)a32() << 16)); break;   // exact to 1/65536
    case CMD_FP_ABS: { const int64_t v = s32(); out_fix(v < 0 ? -v : v); break; }
    case CMD_LERP: {
        const int64_t a = s32(); const int64_t b = s32(); const int64_t t = s32();
        out_fix(a + ((b - a) * t) / 65536);
        break;
    }
    case CMD_CLAMP16: {
        const int16_t v = s16(); const int16_t lo = s16(); const int16_t hi = s16();
        out_int(v < lo ? lo : v > hi ? hi : v, 2, true);
        break;
    }
    case CMD_FP_ROUND: { const int64_t v = s32(); out_int((v + FP_HALF) >> 16, 2, true); break; }
    case CMD_FP_FLOOR: { const int64_t v = s32(); out_int(v >> 16, 2, true); break; }
    case CMD_FP_CEIL:  { const int64_t v = s32(); out_int((v + FP_ONE - 1) >> 16, 2, true); break; }
    case CMD_FP_FRAC: {                         // RAW: the 16 fraction bits; INT/REAL: the fraction
        const uint32_t f = a32() & 0xFFFF;
        if (out_format == COPRO_FMT_RAW) out_int(f, 2, false); else out_fix(f);
        break;
    }
    case CMD_FP_FROM_INT: out_fix((int64_t)s16() * 65536); break;
    case CMD_FP_MIN: { const int64_t a = s32(); const int64_t b = s32(); out_fix(a < b ? a : b); break; }
    case CMD_FP_MAX: { const int64_t a = s32(); const int64_t b = s32(); out_fix(a > b ? a : b); break; }

    // ---- vectors and matrices (16.16; each product in 64 bits)
    case CMD_VEC_DOT: {
        int64_t v[6]; for (int i = 0; i < 6; i++) v[i] = s32();
        out_fix(fmul(v[0], v[3]) + fmul(v[1], v[4]) + fmul(v[2], v[5]));
        break;
    }
    case CMD_VEC_CROSS: {
        int64_t v[6]; for (int i = 0; i < 6; i++) v[i] = s32();
        out_fix(fmul(v[1], v[5]) - fmul(v[2], v[4]));
        out_fix(fmul(v[2], v[3]) - fmul(v[0], v[5]));
        out_fix(fmul(v[0], v[4]) - fmul(v[1], v[3]));
        break;
    }
    case CMD_VEC_ADD: {
        int64_t v[6]; for (int i = 0; i < 6; i++) v[i] = s32();
        for (int i = 0; i < 3; i++) out_fix(v[i] + v[i + 3]);
        break;
    }
    case CMD_VEC_SCALE: {
        int64_t v[4]; for (int i = 0; i < 4; i++) v[i] = s32();
        for (int i = 0; i < 3; i++) out_fix(fmul(v[i], v[3]));
        break;
    }
    case CMD_VEC_LEN: { int64_t v[3]; for (int i = 0; i < 3; i++) v[i] = s32(); out_fix(vec_len(v[0], v[1], v[2])); break; }
    case CMD_VEC_NORMALIZE: {
        int64_t v[3]; for (int i = 0; i < 3; i++) v[i] = s32();
        const int64_t l = vec_len(v[0], v[1], v[2]);
        for (int i = 0; i < 3; i++) out_fix(l == 0 ? 0 : (v[i] * 65536) / l);
        break;
    }
    case CMD_VEC_REFLECT: {                     // r = i - 2 (i.n) n
        int64_t v[6]; for (int i = 0; i < 6; i++) v[i] = s32();
        int64_t d2 = 2 * (fmul(v[0], v[3]) + fmul(v[1], v[4]) + fmul(v[2], v[5]));
        d2 = clamp64(d2, INT32_MIN, INT32_MAX);  // keeps d2 * n inside 64 bits
        for (int i = 0; i < 3; i++) out_fix(v[i] - fmul(d2, v[i + 3]));
        break;
    }
    case CMD_MAT_TRANSFORM: {
        int64_t m[4][4], v[4];
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) m[r][c] = s32();
        for (int i = 0; i < 4; i++) v[i] = s32();
        for (int r = 0; r < 4; r++) {
            int64_t acc = 0;
#pragma GCC unroll 4
            for (int c = 0; c < 4; c++) acc += fmul(m[r][c], v[c]);
            out_fix(acc);
        }
        break;
    }
    case CMD_PERSPECTIVE: {
        const int64_t px = s32(); const int64_t py = s32(); int64_t pz = s32(); const int64_t f = s32();
        if (pz == 0) { pz = 1; flags |= COPRO_ST_DIV0; }
        out_fix((f * px) / pz);
        out_fix((f * py) / pz);
        out_fix(((int64_t)1 << 32) / pz);
        break;
    }
    case CMD_MAT_IDENTITY: {
        const int64_t m[4][4] = { { FP_ONE, 0, 0, 0 }, { 0, FP_ONE, 0, 0 }, { 0, 0, FP_ONE, 0 }, { 0, 0, 0, FP_ONE } };
        push_matrix(m);
        break;
    }
    case CMD_MAT_ROTX: rot_matrix(0, a8()); break;
    case CMD_MAT_ROTY: rot_matrix(1, a8()); break;
    case CMD_MAT_ROTZ: rot_matrix(2, a8()); break;
    case CMD_MAT_MUL: {
        int64_t a[4][4], b[4][4], m[4][4];
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) a[r][c] = s32();
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) b[r][c] = s32();
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
            int64_t acc = 0;
#pragma GCC unroll 4
            for (int k = 0; k < 4; k++) acc += fmul(a[r][k], b[k][c]);
            m[r][c] = acc;
        }
        push_matrix(m);
        break;
    }
    case CMD_MAT_SCALE: {
        int64_t v[3]; for (int i = 0; i < 3; i++) v[i] = s32();
        const int64_t m[4][4] = { { v[0], 0, 0, 0 }, { 0, v[1], 0, 0 }, { 0, 0, v[2], 0 }, { 0, 0, 0, FP_ONE } };
        push_matrix(m);
        break;
    }
    case CMD_MAT_TRANSLATE: {
        int64_t v[3]; for (int i = 0; i < 3; i++) v[i] = s32();
        const int64_t m[4][4] = { { FP_ONE, 0, 0, v[0] }, { 0, FP_ONE, 0, v[1] }, { 0, 0, FP_ONE, v[2] }, { 0, 0, 0, FP_ONE } };
        push_matrix(m);
        break;
    }

    default: return false;
    }
    return true;
}

// ---------------------------------------------------------------- |HELP's text
// The text (help_text.c, in flash) wrapped to the CPC's window: words never split across a line
// unless longer than it, lines ended CR LF, a column short of the width (a full line of the
// CPC's own wraps by itself). Into card memory, then sent HELP_PART bytes a request.
#define HELP_MEM  0x648000u                     // card memory: the wrapped text (32K at most)
#define HELP_MAX  32768u
#define HELP_PART 512u                          // bytes a request (the result queue holds 1K)
static uint32_t help_wrap(const char *t, int width, uint8_t *o) {
    const int w = width < 20 ? 39 : width - 1;
    uint32_t n = 0;
    int col = 0;
    while (*t && n + 8 < HELP_MAX) {
        if (*t == '\n') { if (n && o[n - 1] == ' ') n--; o[n++] = '\r'; o[n++] = '\n'; col = 0; t++; continue; }
        if (*t == ' ') { t++; if (col > 0 && col < w) { o[n++] = ' '; col++; } continue; }
        int len = 0;                            // a word: to a space, or just after a comma or colon
        while (t[len] && t[len] != ' ' && t[len] != '\n') { len++; if (t[len - 1] == ',' || t[len - 1] == ':') break; }
        if (col > 0 && col + len > w) {         // the word on the next line
            if (o[n - 1] == ' ') n--;
            o[n++] = '\r'; o[n++] = '\n'; col = 0;
        }
        for (int i = 0; i < len && n + 8 < HELP_MAX; i++) {
            if (col >= w) { o[n++] = '\r'; o[n++] = '\n'; col = 0; }
            o[n++] = (uint8_t)t[i]; col++;
        }
        t += len;
    }
    return n;
}
static void help_send(void) {                   // CMD_HELP: part width n name -> len(2), then len bytes
    const uint8_t part = a8(), width = a8(), n = a8();
    char name[24];
    unsigned k = 0;
    for (unsigned i = 0; i < n; i++) {          // (a bar and spaces left out, any case)
        const uint8_t c = a8();
        if (c == '|' || c == ' ') continue;
        if (k < sizeof name - 1) name[k++] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    name[k] = 0;
    const char *t = 0;
    char miss[64];
    if (!k) t = help_overview;
    else {
        for (unsigned i = 0; i < help_count && !t; i++) if (!strcmp(help_entries[i].name, name)) t = help_entries[i].text;
        if (!t) {
            static const char a[] = "No command |", b[] = " here. |HELP lists them.\n";
            unsigned m = 0;
            for (const char *q = a; *q; q++) miss[m++] = *q;
            for (unsigned i = 0; i < k && m < 30; i++) miss[m++] = name[i];
            for (const char *q = b; *q; q++) miss[m++] = *q;
            miss[m] = 0;
            t = miss;
        }
    }
    uint8_t *const buf = mem_ptr_nz(HELP_MEM);
    const uint32_t total = buf ? help_wrap(t, width, buf) : 0;
    const uint32_t at = (uint32_t)part * HELP_PART;
    const uint32_t len = at < total ? (total - at < HELP_PART ? total - at : HELP_PART) : 0;
    res8((uint8_t)len); res8((uint8_t)(len >> 8));
    for (uint32_t i = 0; i < len; i++) res8(buf[at + i]);
}

static void execute(uint8_t op, uint32_t len);   // (LIST_RUN runs its commands through it)
static void execute_rest(uint8_t op, uint32_t len) {   // the rest (in flash), after execute's start
    switch (op) {
    case CMD_HELP: help_send(); break;
    case CMD_ZBUF_CLEAR: {
        zs_wait();
        const uint32_t n = (uint32_t)vpw * (uint32_t)vph * 2u, za = zbuf_addr & 0xFFFFFF;
        const bool all = zr_all;
        texv_wrote(zbuf_addr, n);
        zr_all = all;
        // just the part written since the last clear: the rest is still all 0xFFFF. Only for a
        // Z-buffer in PSRAM clear of the copro's own areas and of the v7 texture, as one block,
        // 4-aligned, an even width (rows start on whole words)
        const uint32_t tl = tex_addr & 0xFFFFFF, tn = 2u << tex_w_log2 << tex_h_log2;
        if (!copro_zbuf_full && zb_base && vph <= ZV_ROWS && vpw <= 32767 && za >= 0x80000
            && !(za < 0x600000u && za + n > 0x380000u) && !(tl < za + n && tl + tn > za)) {
            // lazily: the rows emptied, nothing written (an earlier clear's DMA let finish)
            if (dma_hi) { hal_dma_wait(); dma_hi = 0; }
            if (!zv_on) zr_all = true;              // (what it held before: not known to be 0xFFFF)
            zv_on = true; zv_base = zb_base; zv_w = vpw; zv_h = vph;
            zv_lo_a = za; zv_hi_a = za + n;
            for (int r = 0; r < vph; r++) { zv_l[r] = 1; zv_r[r] = 0; }
            zr_addr = za; zr_w = (uint32_t)vpw; zr_h = (uint32_t)vph;
            zr_x0 = zr_y0 = 1 << 30; zr_x1 = zr_y1 = -1;
            break;
        }
        zv_flush();
        const bool part = !zr_all && !copro_zbuf_full && zb_base && !((uintptr_t)zb_base & 3) && !(vpw & 1) && za >= 0x80000
                       && !(za < 0x600000u && za + n > 0x380000u) && !(tl < za + n && tl + tn > za);
        if (!part) {
            uint8_t *p = n ? mem_ptr(zbuf_addr) : 0, *e = n ? mem_ptr(zbuf_addr + n - 1) : 0;
            if (p && e == p + n - 1 && !((uintptr_t)p & 3) && !(n & 3) && zbuf_addr >= 0x80000) {
                hal_dma_fill32(p, 0xFFFFFFFFu, n / 4);    // by DMA, while the next commands come in
                dma_lo = zbuf_addr; dma_hi = zbuf_addr + n;
                copro_work.mem += n;
            } else if (p && e == p + n - 1) { memset(p, 0xFF, n); copro_work.mem += n; }   // one block
            else for (uint32_t i = 0; i < n / 2; i++) mem_wr16(zbuf_addr + i * 2, 0xFFFF);
        } else if (zr_x1 >= zr_x0) {
            const int x0 = zr_x0 & ~1, x1 = zr_x1 | 1, y0 = zr_y0, y1 = zr_y1;   // (whole words)
            const uint32_t rows = (uint32_t)(y1 - y0 + 1), cols = (uint32_t)(x1 - x0 + 1), row = (uint32_t)vpw * 2u;
            hal_dma_wait();
            if (rows * cols * 2u + rows * 64u < rows * row) {   // a row at a time (64: a DMA's start, as bytes)
                for (int y = y0; y <= y1; y++)
                    hal_dma_fill32(zb_base + (uint32_t)y * row + (uint32_t)x0 * 2u, 0xFFFFFFFFu, cols / 2u);
                copro_work.mem += rows * cols * 2u;
            } else {                                // whole rows: one DMA
                hal_dma_fill32(zb_base + (uint32_t)y0 * row, 0xFFFFFFFFu, rows * row / 4u);
                copro_work.mem += rows * row;
            }
            dma_lo = za + (uint32_t)y0 * row; dma_hi = za + (uint32_t)(y1 + 1) * row;
        }
        zr_all = false; zr_addr = za; zr_w = (uint32_t)vpw; zr_h = (uint32_t)vph;
        zr_x0 = zr_y0 = 1 << 30; zr_x1 = zr_y1 = -1;
        break;
    }
    case CMD_TEX_SIZE: {
        const uint8_t tw = a8(), th = a8();
        tex_w_log2 = tex_h_log2 = 0;
        while ((1 << tex_w_log2) < tw && tex_w_log2 < 8) tex_w_log2++;
        while ((1 << tex_h_log2) < th && tex_h_log2 < 8) tex_h_log2++;
        break;
    }
    case CMD_SET_VGA_MODE: (void)a8(); break;
    case CMD_SCREEN: { const uint8_t s = a8(), o = a8(); cpcvid_auto = 0; cpcvid_screen = s ? 1 : 0; if (o != 0xFF) cpcvid_output = o < DVI_OUTPUTS ? o : 0; break; }

    case CMD_HDMI: {
        const uint8_t s = a8(), keep = a8();
        if (s < 3) cpcvid_shape = s;
        if (keep == 1 && !copro_settings_save()) flags |= COPRO_ST_OVF;
        break;
    }

    case CMD_CONFIG: {
        const uint8_t item = a8(), v = a8();
        if (item == 0xFF ? !copro_settings_save() : !copro_setting_set(item, v)) flags |= COPRO_ST_OVF;
        break;
    }
    case CMD_CONFIG_GET: {
        const int v = copro_setting_get(a8());
        if (v < 0) flags |= COPRO_ST_OVF;
        out_int(v < 0 ? 0 : v, 1, false);
        break;
    }
    case CMD_GFX_GET: {
        const int x = s16(), y = s16();
        if (sf_mode) { out_int(x < 0 || y < 0 || x >= imgw || y >= imgh ? 0 : wget_raw(x, y + PAGE_LINES * (pg_double ? pg_draw : 0)), 2, false); break; }
        unsigned c = x >= 0 && y >= 0 && x < v9990_image_width() && y < v9990_image_height() ? v9990_get_dot(x, y) : 0;
        if (c8_on && v9990_bits_per_dot() == 16) c = c16_8(c);
        out_int(c, 2, false);
        break;
    }

    // ---- CPC canvas
    case CMD_CPC_POKE: { const uint16_t a = a16(); const uint8_t v = a8(); canvas_put(a, v); break; }
    case CMD_CPC_FILL: {
        const uint16_t a = a16(), n = a16(); const uint8_t v = a8();
        uint32_t left = n < 16384 ? n : 16384, off = a & 0x3FFFu;   // (as canvas_put a byte at a time:
        copro_work.canvas += left;                                  // the run, wrapping at 16K)
        if (canvas) while (left) {
            const uint32_t k = 0x4000u - off < left ? 0x4000u - off : left;
            fill_run(canvas + off, v, k);
            mark_range(off, k);
            off = (off + k) & 0x3FFFu; left -= k;
        }
        break;
    }
    case CMD_CPC_PIXEL_M0: { const uint8_t x = a8(); const uint8_t y = a8(); cpc_plot(0, x, y, a8()); break; }
    case CMD_CPC_PIXEL_M1: { const uint8_t x = a8(); const uint8_t y = a8(); cpc_plot(1, x, y, a8()); break; }
    case CMD_CPC_PIXEL_M2: { const uint16_t x = a16(); const uint8_t y = a8(); cpc_plot(2, x, y, a8()); break; }
    case CMD_CPC_LINE: {
        const uint8_t m = a8();
        const int x1 = s16(), y1 = s16(), x2 = s16(), y2 = s16();
        cpc_line(m, x1, y1, x2, y2, a8());
        break;
    }
    case CMD_CPC_RECT_FILL: {
        const uint8_t m = a8();
        const int x = s16(), y = s16(), w = s16(), h = s16();
        const uint8_t i = a8();
        if (w > 0) for (int r = y; r < y + h; r++) {
            if (fd_slow()) for (int c = x; c < x + w; c++) cpc_plot(m, c, r, i);
            else cpc_hspan(m, r, x, x + w - 1, i);
        }
        break;
    }
    case CMD_CPC_SCROLL_HW: canvas_ma = a16() & 0x3FFF; break;

    // ---- 3D rasteriser
    case CMD_TRI_FLAT: case CMD_TRI_OUTLINE: case CMD_GFX_TRIANGLE: {
        vtx_t p[3];
        memset(p, 0, sizeof p);
        for (int i = 0; i < 3; i++) { p[i].x = s16(); p[i].y = s16(); }
        const unsigned col = a16();
        if (op == CMD_TRI_FLAT) triangle(p[0], p[1], p[2], 0, col);
        else {
            line2d(p[0].x, p[0].y, p[1].x, p[1].y, col);
            line2d(p[1].x, p[1].y, p[2].x, p[2].y, col);
            line2d(p[2].x, p[2].y, p[0].x, p[0].y, col);
        }
        break;
    }
    case CMD_TRI_FLAT_Z: {
        vtx_t p[3];
        memset(p, 0, sizeof p);
        for (int i = 0; i < 3; i++) { p[i].x = s16(); p[i].y = s16(); p[i].z = a16(); }
        const unsigned col = a16();
        triangle(p[0], p[1], p[2], 1, col);
        break;
    }
    case CMD_TRI_TEXTURED: case CMD_TRI_TEXTURED_Z: {
        const bool z = op == CMD_TRI_TEXTURED_Z;
        vtx_t p[3];
        memset(p, 0, sizeof p);
        for (int i = 0; i < 3; i++) {
            p[i].x = s16(); p[i].y = s16();
            if (z) p[i].z = a16();
            p[i].u = a8(); p[i].v = a8();
        }
        triangle(p[0], p[1], p[2], z ? 3 : 2, 0);
        break;
    }
    case CMD_SPAN_DRAW: {
        const int y = s16(); const int xs = s16(); const int xe = s16();
        const uint16_t z0 = a16(); const uint16_t z1 = a16();
        const uint8_t u0 = a8(); const uint8_t u1 = a8(); const uint8_t v0 = a8(); const uint8_t v1 = a8();
        span_tex(y, xs, xe, true, z0, z1, u0, u1, v0, v1);
        break;
    }
    case CMD_LINE_3D: {
        const int x0 = s16(); const int y0 = s16(); const uint16_t z0 = a16();
        const int x1 = s16(); const int y1 = s16(); const uint16_t z1 = a16();
        line3d(x0, y0, z0, x1, y1, z1, a16());
        break;
    }
    case CMD_BILLBOARD: {
        const int sx = s16(); const int sy = s16(); const int z = a16(); const int w = s16(); const int h = s16();
        const vtx_t a = { sx, sy, z, 0, 0 }, b = { sx + w, sy, z, 255, 0 };
        const vtx_t c = { sx, sy + h, z, 0, 255 }, d = { sx + w, sy + h, z, 255, 255 };
        triangle(a, b, c, 3, 0);
        triangle(b, d, c, 3, 0);
        break;
    }

    // ---- 2D
    case CMD_GFX_FILL: {
        const int x = s16(); const int y = s16(); const int w = s16(); const int h = s16();
        const unsigned col = a16();
        for (int r = y; r < y + h; r++) span_flat(r, x, x + w, col);
        break;
    }
    case CMD_GFX_CLS: {
        const unsigned col = a16();
        for (int r = vpy0; r < vpy0 + vph; r++) span_flat(r, vpx0, vpx0 + vpw, col);
        break;
    }
    case CMD_GFX_BLIT: {
        const int sx = s16(); const int sy = s16(); const int dx = s16(); const int dy = s16();
        const int w = s16(); const int h = s16();
        copy_block(sx, sy, dx, dy, w, h);
        break;
    }
    case CMD_GFX_SCROLL: {                      // moves (x+dx, y+dy) to (x, y)
        const int x = s16(); const int y = s16(); const int w = s16(); const int h = s16();
        const int dx = s16(); const int dy = s16();
        copy_block(x + dx, y + dy, x, y, w, h);
        break;
    }
    case CMD_GFX_LINE: {
        const int x0 = s16(); const int y0 = s16(); const int x1 = s16(); const int y1 = s16();
        line2d(x0, y0, x1, y1, a16());
        break;
    }
    case CMD_GFX_PIXEL: { const int x = s16(); const int y = s16(); pix(x, y, a16()); break; }
    case CMD_GFX_RECT: {
        const int x = s16(); const int y = s16(); const int w = s16(); const int h = s16();
        const unsigned c = a16();
        if (w > 0 && h > 0) {
            span_flat(y, x, x + w, c);
            span_flat(y + h - 1, x, x + w, c);
            rect_sides(x, y, w, h, c);
        }
        break;
    }
    case CMD_GFX_CIRCLE: case CMD_GFX_CIRCLE_FILL: {
        const int cx = s16(); const int cy = s16(); const int r = s16();
        circle(cx, cy, r, a16(), op == CMD_GFX_CIRCLE_FILL);
        break;
    }
    case CMD_GFX_SPRITE: {                      // texture -> image; texels equal to key are skipped
        const int sx = s16(); const int sy = s16(); const int dx = s16(); const int dy = s16();
        const int w = s16(); const int h = s16();
        const uint16_t key = a16();
        const unsigned tw = 1u << tex_w_log2;
        for (int r = 0; r < h; r++) {
            const uint32_t a = tex_addr + ((uint32_t)(sy + r) * tw + (uint32_t)sx) * 2u;
            uint8_t *const p = w > 0 && w <= 512 ? mem_ptr(a) : 0;
            if (p && fd_vram && fd_bpp == 8 && mem_ptr(a + 2u * (uint32_t)w - 1) == p + 2 * w - 1) {
                // (8 bits a dot: a texel's low byte is its dot, as pix() writes it)
                uint8_t *const row = span_run;
                get_run(row, p, 2 * w);
                copro_work.mem += 2u * (uint32_t)w;
                int rs = -1;
                for (int c = 0; c < w; c++) {
                    const uint16_t t = (uint16_t)(row[2 * c] | row[2 * c + 1] << 8);
                    if (t == key) { if (rs >= 0) { row_put(dx + rs, dy + r, c - rs, row + rs); rs = -1; } continue; }
                    row[c] = (uint8_t)t;
                    if (rs < 0) rs = c;
                }
                if (rs >= 0) row_put(dx + rs, dy + r, w - rs, row + rs);
                continue;
            }
            for (int c = 0; c < w; c++) {
                const uint16_t t = mem_rd16(tex_addr + ((uint32_t)(sy + r) * tw + (uint32_t)(sx + c)) * 2u);
                if (t != key) pix(dx + c, dy + r, t);
            }
        }
        break;
    }
    case CMD_GFX_HLINE: {
        const int x1 = s16(); const int x2 = s16(); const int y = s16(); const unsigned c = a16();
        span_flat(y, x1 < x2 ? x1 : x2, (x1 < x2 ? x2 : x1) + 1, c);
        break;
    }
    case CMD_GFX_VLINE: {
        const int x = s16(); const int y1 = s16(); const int y2 = s16(); const unsigned c = a16();
        vline(x, y1, y2, c);
        break;
    }

    // ---- fonts and text
    case CMD_FONT_WRITE: {
        const uint8_t f = a8(), first = a8(), count8 = a8();
        const unsigned count = count8 ? count8 : 256u;
        if (f == 0 || f > 7) { arg_at += count * 8u; flags |= COPRO_ST_OVF; break; }
        uint8_t *dst = mem_ptr(FONT_MEM + f * 2048u);
        if (!(font_have & (1u << f))) memcpy(dst, font_ub8, 2048);   // start from font 0
        for (unsigned i = 0; i < count * 8u; i++) {
            const uint8_t v = a8();
            if (first * 8u + i < 2048u) dst[first * 8u + i] = v;
        }
        font_have |= (uint8_t)(1u << f);
        break;
    }
    case CMD_FONT_SAVE: font_save(a8()); break;
    case CMD_GTEXT: {
        const int x = s16(); const int y = s16(); const unsigned fg = a16(); const unsigned bg = a16();
        const int font = a8(); const int scale = a8(); const uint32_t n = a8();
        const text_style_t st = { fg, bg, bg == 0xFFFF, 0 };
        text(x, y, scale, font, n, true, &st);
        break;
    }
    case CMD_CTEXT: {
        const int mode = a8(); const int x = s16(); const int y = s16(); const unsigned ink = a8();
        const unsigned bg = a8(); const int font = a8(); const int scale = a8(); const uint32_t n = a8();
        const text_style_t st = { ink, bg, bg == 255, mode };
        text(x, y, scale, font, n, false, &st);
        break;
    }

    // ---- sprites and objects
    case CMD_SPR_DEF: {
        const uint8_t id = a8(), w = a8(), h = a8(), key = a8();
        if (id >= SPR_MAX || !w || !h || w > 64 || h > 64) { flags |= COPRO_ST_OVF; break; }
        spr[id].w = w; spr[id].h = h; spr[id].key = key; spr[id].defined = 1;
        memset(spr_data(id), key, (size_t)w * h);
        { uint8_t *m = spr_mask(id); if (m) memset(m, 0, (size_t)w * h); }
        break;
    }
    case CMD_SPR_ROW: {
        const uint8_t id = a8(), row = a8(), n = a8();
        uint8_t *d = id < SPR_MAX && spr[id].defined && row < spr[id].h ? spr_data(id) : 0;
        for (unsigned i = 0; i < n; i++) {
            const uint8_t ch = a8();
            if (!d || i >= spr[id].w) continue;
            int v = -1;
            if (ch == '.' || ch == ' ') v = spr[id].key;
            else if (ch >= '0' && ch <= '9') v = spr_map[ch - '0'];
            else if (ch >= 'A' && ch <= 'F') v = spr_map[ch - 'A' + 10];
            else if (ch >= 'a' && ch <= 'f') v = spr_map[ch - 'a' + 10];
            if (v < 0) continue;
            d[row * spr[id].w + i] = (uint8_t)v;
            { uint8_t *m = spr_mask(id); if (m) m[row * spr[id].w + i] = ch != '.' && ch != ' '; }
        }
        break;
    }
    case CMD_SPR_MAP: { const uint8_t i = a8(); const uint8_t v = a8(); spr_map[i & 15] = v; break; }
    case CMD_SPR_GRAB: {
        const uint8_t id = a8(); const int x = s16(), y = s16(); const uint8_t w = a8(), h = a8(), t = a8();
        if (id >= SPR_MAX || !w || !h || w > 64 || h > 64) { flags |= COPRO_ST_OVF; break; }
        uint8_t *d = spr_data(id), *m = spr_mask(id);
        if (!d || !m) break;
        spr[id].w = w; spr[id].h = h; spr[id].key = 0; spr[id].defined = 1;
        memset(m, 0, (size_t)w * h);            // drawn where not 0 (the key)
        for (int r = 0; r < h; r++)
            for (int c = 0; c < w; c++) d[r * w + c] = (uint8_t)tget(t > 3 ? 0 : t, x + c, y + r);
        break;
    }
    case CMD_SPR_PUT: {
        const uint8_t id = a8(); const int x = s16(); const int y = s16(); const uint8_t t = a8();
        spr_draw(id, x, y, t > 3 ? 0 : t);
        break;
    }
    case CMD_OBJ_SET: {
        const uint8_t n = a8(), id = a8(); const int x = s16(); const int y = s16();
        if (n < OBJ_MAX) { obj[n].id = id; obj[n].x = (int16_t)x; obj[n].y = (int16_t)y; }
        break;
    }
    case CMD_OBJ_DRAW: { const uint8_t t = a8(); obj_draw_all(t > 3 ? 0 : t); break; }
    case CMD_OBJ_HIT: { const uint8_t a = a8(); const uint8_t b = a8(); out_int(obj_hit(a, b) ? 1 : 0, 1, false); break; }
    case CMD_OBJ_VEL: {
        const uint8_t n = a8(); const int dx = s16(), dy = s16(), x0 = s16(), y0 = s16(), x1 = s16(), y1 = s16();
        if (n < OBJ_MAX) {
            obj_t *o = &obj[n];
            o->vx = (int16_t)dx; o->vy = (int16_t)dy;
            o->bx0 = (int16_t)x0; o->by0 = (int16_t)y0; o->bx1 = (int16_t)x1; o->by1 = (int16_t)y1;
        }
        break;
    }
    case CMD_OBJ_POS: {
        const uint8_t n = a8();
        out_int(n < OBJ_MAX ? obj[n].x : 0, 2, true); out_int(n < OBJ_MAX ? obj[n].y : 0, 2, true);
        break;
    }

    // ---- escape-time fractals
    case CMD_FRACTAL_RESET: m_cx = m_home[m_type][0]; m_cy = m_home[m_type][1]; m_w = m_home[m_type][2]; break;
    case CMD_FRACTAL_SET: {
        const uint8_t t = a8(); const int32_t kr = s32(), ki = s32();
        m_type = t > 4 ? 0 : t; m_kr = kr / 65536.0; m_ki = ki / 65536.0;
        m_cx = m_home[m_type][0]; m_cy = m_home[m_type][1]; m_w = m_home[m_type][2];
        break;
    }
    case CMD_FRACTAL_VIEW: {
        const int32_t x = s32(), y = s32(), w = s32();
        m_cx = x / 65536.0; m_cy = y / 65536.0; m_w = w > 0 ? w / 65536.0 : 1.0 / 65536.0;
        break;
    }
    case CMD_FRACTAL_PALETTE: {
        const uint8_t which = a8(), n = a8(), in = a8();
        const int p = which ? 1 : 0;
        for (unsigned i = 0; i < n; i++) { const uint8_t c = a8(); if (i < 64) m_pal[p][i] = c; }
        if (n) { m_pal_n[p] = (uint8_t)(n > 64 ? 64 : n); m_pal_in[p] = in; }
        break;
    }
    case CMD_FRACTAL_ZOOM: {
        const int px = s16(); const int py = s16(); const uint8_t f = a8();
        const double step = m_w / m_cols;
        m_cx += (px - m_cols / 2.0) * step;
        m_cy += (py - m_rows / 2.0) * step * target_aspect(m_target);
        if (f) m_w = m_w * 16.0 / f;
        if (m_w < 1e-13) { m_w = 1e-13; flags |= COPRO_ST_OVF; }   // the end of double precision
        break;
    }
    case CMD_FRACTAL_DRAW: {
        const uint8_t t = a8(); const uint16_t it = a16();
        m_target = t > 3 ? 0 : t;
        m_iter = it < 1 ? 1 : it > 4096 ? 4096 : it;
        mandel_size(m_target, &m_cols, &m_rows);
        m_row = 0;                              // copro_task draws it a row at a time
        break;
    }
    case CMD_SURFACE: {
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        const int m = a8();
        const bool ok = m >= 1 && m <= 6 && !(a & 3) && a >= 0x80000u && a + 0x80000u <= 0x800000u;
        if (m && !ok) { flags |= COPRO_ST_OVF; break; }   // (not a place for one: as it was)
        sf_mode = (uint8_t)m; sf_at = a;
        vp_x = vp_y = vp_w = vp_h = 0;
        pg_double = false; pg_draw = 0; flip_wait = false;
        zr_all = true;
        break;
    }
    case CMD_OVERLAY: {
        const int n = a8(), key = a8(), fl = a8(), x = s16(), y = s16(), w = a16(), h = a16();
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        if (film_on) a = film_page(n, a);
        prog_hold(true);
        if (prog_on) a = prog_page(n, a);
        if (n == 255) { overlays_off(); prog_hold(false); break; }
        if (key == 255) { overlay_off(n); prog_hold(false); break; }
        const int line = fl & 32 ? 1024 : fl & 4 ? 512 : 256, bits = fl & 2 ? 16 : 8, half = line * bits / 16, most = line << (fl & 1);
        const uint8_t *const p = mem_ptr(a);
        if (n >= V9990_OVERLAYS || key > 15 || w < 1 || h < 1 || !p || (a & 3) || a + 0x40000u + (uint32_t)(half * h) > 0x800000u) { flags |= COPRO_ST_OVF; prog_hold(false); break; }
        const uint8_t *px, *colours; int pw, ph;    // (a card program's large picture is shown as the program made it)
        if (prog_on && prog_numbers(n, &px, &colours, &pw, &ph)) v9990_overlay(n, key, x, y, w > most ? most : w, h, false, ph << 8, px, colours, pw, fl & 16, fl & 64);
        else v9990_overlay(n, key, x, y, w > most ? most : w, h, fl & 1, bits, p, p + 0x40000, half, fl & 16, fl & 64);
        prog_hold(false);
        v9990_overlay_alone(n, fl & 128);
        if (fl & 8) { flip_wait = v9990_overlay_shown(); flip_frame = v9990_display_frame(); flip_field = v9990_field(); }
        break;
    }
    case CMD_OVERLAY_NEW: {
        uint32_t at[2];
        res8((uint8_t)ov_open(3, 2, 2, at));
        for (int k = 0; k < 24; k += 8) res8((uint8_t)(at[0] >> k));
        break;
    }
    case CMD_OVERLAY_OPEN: {
        const int m = a8(), d = a8();
        uint32_t at[2];
        res8((uint8_t)ov_open(8, m, d, at));
        for (int i = 0; i < 2; i++) for (int k = 0; k < 24; k += 8) res8((uint8_t)(at[i] >> k));
        break;
    }
    case CMD_OVERLAY_FREE: {
        const int n = a8();
        for (int i = 0; i < V9990_OVERLAYS; i++) if (i != 3 && (n == i || n == 255)) ov_free(i);
        break;
    }
    case CMD_FILM_OPEN: res8((uint8_t)film_open()); break;
    case CMD_FILM_DATA: {
        uint32_t n = a16();
        while (n) {                             // (a piece: to the end of the film's room, or of the queue)
            uint32_t m;
            uint8_t *const to = film_room(&m);
            if (!m) { arg_at += n; flags |= COPRO_ST_OVF; break; }
            if (m > n) m = n;
            const uint8_t *from = arg_src ? arg_src + arg_at : cmdq + (arg_at & (CMDQ_SIZE - 1));
            if (!arg_src && m > CMDQ_SIZE - (arg_at & (CMDQ_SIZE - 1))) m = CMDQ_SIZE - (arg_at & (CMDQ_SIZE - 1));
            memcpy(to, from, m);
            film_put(m);
            arg_at += m; n -= m;
        }
        break;
    }
    case CMD_PROG_OPEN: { char t[64]; const int n = a8(); for (int i = 0; i < n; i++) { const char c = (char)a8(); if (i < 63) t[i] = c; } t[n < 63 ? n : 63] = 0; res8((uint8_t)prog_open(t)); break; }
    case CMD_PROG_KEY: { const int k = a8(); prog_key(k, a8() != 0); break; }
    case CMD_PROG_STATUS: { uint8_t o[12]; prog_status(o); for (int i = 0; i < 12; i++) res8(o[i]); break; }
    case CMD_PROG_CTRL: if (!a8()) prog_close(); break;
    case CMD_PROG_PUT: {
        const int what = a8(); uint32_t n = a16(); bool ok = true;
        if (what == 2) while (n) {              // (a piece: to the end of the queue)
            const uint8_t *const from = arg_src ? arg_src + arg_at : cmdq + (arg_at & (CMDQ_SIZE - 1));
            uint32_t m = n;
            if (!arg_src && m > CMDQ_SIZE - (arg_at & (CMDQ_SIZE - 1))) m = CMDQ_SIZE - (arg_at & (CMDQ_SIZE - 1));
            ok = prog_store(2, from, m) && ok;
            arg_at += m; n -= m;
        } else {
            uint8_t s[4] = { 0 }; for (uint32_t i = 0; i < n; i++) { const uint8_t c = (uint8_t)a8(); if (i < 4) s[i] = c; }
            ok = prog_store(what, s, n);
        }
        res8(ok);
        break;
    }
    case CMD_PROG_SHOW:
    case CMD_FILM_SHOW: {
        const int n = a8(), m = a8(), w = a16(), h = a16();
        uint32_t a[2];
        for (int i = 0; i < 2; i++) { a[i] = a8(); a[i] |= (uint32_t)a8() << 8; a[i] |= (uint32_t)a8() << 16; }
        uint8_t *lo[2], *hi[2];
        for (int i = 0; i < 2; i++) { lo[i] = mem_ptr(a[i]); hi[i] = mem_ptr(a[i] + 0x40000u); }
        if (!(op == CMD_PROG_SHOW ? prog_show : film_show)(n, m, w, h, a, lo, hi)) flags |= COPRO_ST_OVF;
        break;
    }
    case CMD_FILM_CTRL: { const int n = a8(); uint32_t v = a16(); v |= (uint32_t)a8() << 16; film_ctrl(n, v); break; }
    case CMD_FILM_STATUS: { uint8_t o[20]; film_status(o); for (int i = 0; i < 20; i++) res8(o[i]); break; }
    case CMD_PICTURE_OPEN: case CMD_PICTURE_DATA: case CMD_PICTURE_DRAW: case CMD_PICTURE_CTRL: case CMD_PICTURE_STATUS: picture_command(op); break;
    case CMD_ENGINE: {
        const int e = a8();
        if (e != 255) engine_ask(e);
        res8(engine_want); res8(engine_now); res8((uint8_t)(engine_room() / 1024));
        break;
    }
    case CMD_OVERLAY_OWNERS: for (int i = 0; i < 8; i++) res8(ov_taken >> i & 1 ? ov_who[i] : 255); break;
    case CMD_OVERLAY_GET: out_int(v9990_overlay_shown() ? 1 : 0, 1, false); break;
    case CMD_PACK_COLOURS: {
        const uint8_t n = a8();
        for (unsigned i = 0; i < n; i++) { const uint16_t v = a16(); if (i < 16) pk_col[i] = v & 0x7FFF; }
        if (n) { pk_n = n > 16 ? 16 : n; pk_made = false; }
        break;
    }
    case CMD_IMAGE_PACK: {
        const int x = s16(), y = s16(), w = a16(), h = a16();
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        const int f = a8(), d = a8();
        image_pack(x, y, w, h, a, f, d);
        break;
    }
    case CMD_FRACTAL_IMAGE: {
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        const int w = a16(), h = a16(), asp = a16(), it = a16(), f = a8();
        if (w < 1 || h < 1 || w > 1024 || h > 1024 || f > 3) break;
        m_at = a; m_cols = w; m_rows = h; m_fmt = (uint8_t)f;
        m_aspect = (asp ? asp : 256) / 256.0;
        m_iter = it < 1 ? 1 : it > 4096 ? 4096 : it;
        m_target = M_IMAGE;
        m_row = 0;
        break;
    }
    case CMD_FRACTAL_SMOOTH: {
        const uint8_t n = a8(); const uint16_t cyc = a16();
        for (unsigned i = 0; i < n; i++) { const uint16_t v = a16(); if (i < 16) m_sm[i] = v & 0x7FFF; }
        m_sm_n = n > 16 ? 16 : n; m_sm_cycle = cyc ? cyc : 1;
        break;
    }
    case CMD_FRACTAL_GET: res_real_d(m_cx); res_real_d(m_cy); res_real_d(m_w); break;

    // ---- the canvas on the CPC's screen
    case CMD_CANVAS_DIRTY: {
        const uint8_t arg = a8(), b = arg & 1;
        if (canvas_new) { canvas_new = false; mark_all(); }
        if (arg & 2) { canvas_dirty_compact(b); break; }
        // Up to 200 runs (the result queue's room); the bytes reported are cleared, the rest
        // wait for the next request (the CPC asks again until a list is empty). A gap of up
        // to 8 clean bytes joins two runs: a new run costs the Z80 about as much as 8 bytes
        // (about 45 us against 5.25 us a byte in LDIR).
        int runs = 0;
        unsigned i = 0;
        while (i < 16384 && runs < 200) {
            if (!dirty[b][i >> 5]) { i = (i | 31) + 1; continue; }
            if (!is_dirty(b, i)) { i++; continue; }
            unsigned end = i + 1;
            for (;;) {
                if (end < 16384 && !(end & 31) && dirty[b][end >> 5] == 0xFFFFFFFFu) { end += 32; continue; }   // (32 at once)
                if (end < 16384 && is_dirty(b, end)) { end++; continue; }
                unsigned g = 0;
                while (g < 9 && end + g < 16384 && !is_dirty(b, end + g)) g++;
                if (g < 9 && end + g < 16384) { end += g; continue; }
                break;
            }
            res8((uint8_t)i); res8((uint8_t)(i >> 8)); res8((uint8_t)(end - i)); res8((uint8_t)((end - i) >> 8));
            {   // cleared: whole words where it can
                unsigned k = i;
                for (; k < end && (k & 31); k++) dirty[b][k >> 5] &= ~(1u << (k & 31));
                for (; k + 32 <= end; k += 32) dirty[b][k >> 5] = 0;
                for (; k < end; k++) dirty[b][k >> 5] &= ~(1u << (k & 31));
            }
            copro_work.canvas += end - i;               // (the timing model: the bytes reported)
            runs++;
            i = end;
        }
        res8(0); res8(0); res8(0); res8(0);
        break;
    }
    case CMD_CANVAS_TOUCH: mark_all(); break;
    case CMD_GFX_DBUF: {
        const bool on = a8() != 0;
        if (on == pg_double) break;
        // the page shown now is copied into the other, so both start the same
        const int from = on ? 0 : (pg_draw ^ 1), to = from ^ 1;
        v9990_lock();
        const int cw = imgw < 1024 ? imgw : 1024;
        if (fd_vram && !((cw * fd_bpp / 8) & 1) && fd_lb >= cw * fd_bpp / 8) {   // a line: its even bytes, then its odd ones
            const uint32_t nb = (uint32_t)(cw * fd_bpp / 8) / 2u;
            for (int y = 0; y < PAGE_LINES; y++) {
                const uint32_t lf = (uint32_t)((y + PAGE_LINES * from) & fd_hm) * (uint32_t)fd_lb;
                const uint32_t lt = (uint32_t)((y + PAGE_LINES * to) & fd_hm) * (uint32_t)fd_lb;
                for (uint32_t h = 0; h < 2; h++) {
                    const uint8_t *sp = fd_at(lf + h); uint8_t *dp = fd_at(lt + h);
                    for (uint32_t k = 0; k < nb; k++) dp[k] = sp[k];
                }
            }
            copro_work.dots += (uint32_t)PAGE_LINES * (uint32_t)cw; copro_work.reads += (uint32_t)PAGE_LINES * (uint32_t)cw;
        } else
            for (int y = 0; y < PAGE_LINES; y++)
                for (int x = 0; x < cw; x++)
                    wput_raw(x, y + PAGE_LINES * to, wget_raw(x, y + PAGE_LINES * from));
        if (!on) apply_scroll(0);
        v9990_unlock();
        pg_double = on; pg_draw = on ? 1 : 0;
        for (int i = 0; i < OBJ_MAX; i++) obj[i].drawn[to] = obj[i].drawn[from];   // the copy holds them too
        for (int i = 0; i < OBJ_MAX; i++) {
            obj[i].dx[to] = obj[i].dx[from]; obj[i].dy[to] = obj[i].dy[from];
            obj[i].dw[to] = obj[i].dw[from]; obj[i].dh[to] = obj[i].dh[from]; obj[i].target[to] = obj[i].target[from];
            const uint8_t *a = mem_ptr(OBJ_MEM + (uint32_t)from * 0x10000u + (uint32_t)i * 4096u);
            uint8_t *b = mem_ptr(OBJ_MEM + (uint32_t)to * 0x10000u + (uint32_t)i * 4096u);
            if (a && b) memcpy(b, a, 4096);
        }
        for (int i = 0; i < MODEL_MAX; i++) {
            uint8_t *m = model_mem(i);
            if (!m) continue;
            m[MD_DRAWN + 2 * to] = m[MD_DRAWN + 2 * from]; m[MD_TARGET + 2 * to] = m[MD_TARGET + 2 * from];
            memcpy(m + MD_LAST + 256 * to, m + MD_LAST + 256 * from, 256);
        }
        break;
    }
    case CMD_GFX_FLIP:
        if (sf_mode) { if (pg_double) pg_draw ^= 1; break; }   // (not shown: the other page, that is all)
        if (pg_double) {
            v9990_lock();
            apply_scroll(pg_draw);              // the page drawn, with the scroll set since
            v9990_unlock();
            pg_draw ^= 1;
        }
        flip_wait = true;                       // copro_task holds the queue until it shows
        flip_frame = v9990_display_frame();
        flip_field = v9990_field();
        break;
    case CMD_DRAW_RESET: {
        // |GFX has just set B1 at 8 bits a dot: with setting 8 on, at 16 (R#6 CLRM, R#13), and commands' colours stay
        // BD8 numbers. R#27 (P1's priorities: nothing here) marks it, so that |GFX,16, which begins with a chip
        // reset, is told from it, and |CANVAS keeps it
        v9990_lock();
        if (hc_mode && v9990_get_reg(6) == 0x82 && (v9990_get_reg(13) & 0xC0) == 0x40) {
            v9990_set_reg(6, 0x83); v9990_set_reg(13, 0); v9990_set_reg(27, 0x0F);
        }
        c8_set = v9990_get_reg(6) == 0x83 && v9990_get_reg(27) == 0x0F;
        c8_on = c8_opt || c8_set;
        v9990_unlock();
        for (int i = 0; i < OBJ_MAX; i++) { obj[i].id = 255; obj[i].drawn[0] = obj[i].drawn[1] = false; obj[i].vx = obj[i].vy = 0; }
        for (int i = 0; i < 16; i++) spr_map[i] = (uint8_t)i;
        for (int i = 0; i < MODEL_MAX; i++) { uint8_t *m = model_mem(i); if (m) model_forget(m); }
        if (pg_double || scr_ax || scr_ay || scr_bx || scr_by) {
            scr_ax = scr_ay = scr_bx = scr_by = 0;
            v9990_lock(); apply_scroll(0); v9990_unlock();
        }
        pg_double = false; pg_draw = 0; flip_wait = false; d2_mode = 0;
        vp_x = vp_y = vp_w = vp_h = 0;
        sf_mode = 0;
        m_row = -1;
        if (!sc_sf) scope_off();                // (one in a SURFACE is another program's as likely as not: it goes on)
        break;
    }

    // ---- 3D models
    case CMD_MODEL_DEF: {
        const uint8_t id = a8(), nv = a8(), ne = a8();
        uint8_t *m = model_mem(id);
        const bool ok = m && nv <= MODEL_VMAX && ne <= MODEL_EMAX;
        if (!ok) flags |= COPRO_ST_OVF;
        if (m) { m[MD_NV] = 0; m[MD_NF] = 0; m[MD_TEX] = 255; model_forget(m); }
        for (unsigned i = 0; i < nv * 3u; i++) { const uint8_t b = a8(); if (ok) m[MD_VERTS + i] = b; }
        for (unsigned i = 0; i < ne * 2u; i++) { const uint8_t b = a8(); if (ok) m[MD_EDGES + i] = b; }
        if (ok) { m[MD_NE] = ne; m[MD_NV] = nv; }
        break;
    }
    case CMD_MODEL_DRAW: {
        const uint8_t id = a8(), t = a8(), ax = a8(), ay = a8(), az = a8();
        const int x = s16(), y = s16(), size = s16(); const unsigned c = a16();
        const uint8_t fl = a8(); const unsigned bg = a16();
        if (t >= 4 && t <= 6) {                 // both screens, one command
            const int cm = t - 3;
            model_draw(id, 0, ax, ay, az, x, y, size, c & 0xFF, fl, bg & 0xFF);
            model_draw(id, cm, ax, ay, az, (int)lround((x - 128) * target_aspect(cm)) + (80 << (cm - 1)), y - 6,
                       size, c >> 8, fl, bg >> 8);
        } else model_draw(id, t > 3 ? 0 : t, ax, ay, az, x, y, size, c, fl, bg);
        break;
    }

    case CMD_VMATH: {
        const uint8_t fn = a8(), d = a8();
        const uint16_t n = a16();
        vm_int = (fn & VM_SCALAR_INT) != 0;
        vmath_run(fn & 0x7F, d, n);
        vm_int = false;
        break;
    }
    case CMD_TEX_DEF: {
        const uint8_t slot = a8(), w = a8(), h = a8();
        const int wl = log2_size(w), hl = log2_size(h);
        if (slot >= TEXS_MAX || wl < 0 || hl < 0) { flags |= COPRO_ST_OVF; break; }
        texs_wl[slot] = (uint8_t)wl; texs_hl[slot] = (uint8_t)hl;
        texc_forget(); texm_forget(slot);
#if !(defined(UB_DEVICE) && UB_DEVICE)
        if (getenv("CPCSE_W_DBG")) { const uint8_t *t = texs_data(slot); printf("[w] tex %u %ux%u:", slot, w, h); for (int i = 0; i < 16 && t; i++) printf(" %02X", t[i * 65]); printf("\n"); }
#endif
        break;
    }
    case CMD_TEX_GRAB: {
        const uint8_t slot = a8();
        const int x = s16(), y = s16();
        uint8_t *t = texs_data(slot);
        if (!t || texs_wl[slot] == 255) { flags |= COPRO_ST_OVF; break; }
        texc_forget();
        const int wl = texs_wl[slot], w = 1 << wl, h = 1 << texs_hl[slot];
        (void)w;
        grab_block(t, wl, h, x, y);
        break;
    }
    case CMD_MODEL_UV: {
        const uint8_t id = a8(), slot = a8(), nf = a8();
        uint8_t *m = model_mem(id);
        uint8_t *uv = m ? mem_ptr(MODEL_UV_MEM + (uint32_t)id * 512u) : 0;
        const bool ok = m && uv && nf <= MODEL_FMAX;
        if (!ok) flags |= COPRO_ST_OVF;
        for (unsigned i = 0; i < nf * 8u; i++) { const uint8_t b = a8(); if (ok) uv[i] = b; }
        if (m) m[MD_TEX] = ok && slot < TEXS_MAX ? slot : 255;
        break;
    }
    case CMD_TRI_PERSP: {
        const uint8_t slot = a8(), fl = a8();
        pvtx_t p[3];
        for (int i = 0; i < 3; i++) {
            p[i].x = (float)s16(); p[i].y = (float)s16(); p[i].w = (float)a16();
            p[i].u = (float)a16() / 256.f; p[i].v = (float)a16() / 256.f;
        }
        if (slot >= TEXS_MAX || texs_wl[slot] == 255) { flags |= COPRO_ST_OVF; break; }
        tri_persp(p[0], p[1], p[2], slot, (fl & 1) != 0, 0, 0);
        break;
    }
    case CMD_MODEL_FACES: {
        const uint8_t id = a8(), nf = a8(), shade = a8();
        uint8_t *m = model_mem(id);
        const bool ok = m && nf <= MODEL_FMAX;
        if (!ok) flags |= COPRO_ST_OVF;
        if (m) { m[MD_NF] = 0; m[MD_TEX] = 255; model_forget(m); }
        for (unsigned i = 0; i < nf * 6u; i++) { const uint8_t b = a8(); if (ok) m[MD_FACES + i] = b; }
        if (ok) { m[MD_NF] = nf; m[MD_SHADE] = shade; }
        break;
    }

    // ---- the 3D world
    case CMD_W_VERTS: case CMD_W_FACES: {
        const unsigned first = a16(); const uint8_t n = a8();
        const bool v = op == CMD_W_VERTS;
        const unsigned sz = v ? 6u : WF_SIZE, max = v ? WV_MAX : WF_MAX;
        const uint32_t base = v ? WV_MEM : WF_MEM;
        for (unsigned i = 0; i < n; i++)
            for (unsigned k = 0; k < sz; k++) {
                const uint8_t b = a8();
                uint8_t *p = first + i < max ? mem_ptr(base + (first + i) * sz + k) : 0;
                if (p) *p = b; else flags |= COPRO_ST_OVF;
            }
#if !(defined(UB_DEVICE) && UB_DEVICE)
        if (getenv("CPCSE_W_DBG") && first < 16) {
            printf("[w] %s %u:", v ? "verts" : "faces", first);
            for (unsigned i = 0; i < n && i < 8; i++) {
                const uint8_t *q = mem_ptr(base + (first + i) * sz);
                if (v) printf(" (%d %d %d)", (int16_t)(q[0] | q[1] << 8), (int16_t)(q[2] | q[3] << 8), (int16_t)(q[4] | q[5] << 8));
                else printf(" [%u %u %u %u c%02X s%u f%u %u %u %u %u]", q[0] | q[1] << 8, q[2] | q[3] << 8, q[4] | q[5] << 8, q[6] | q[7] << 8, q[8], q[9], q[10], q[11], q[12], q[13], q[14]);
            }
            printf("\n");
        }
#endif
        break;
    }
    case CMD_W_CAMERA: {
        wcam.ex = s16(); wcam.ey = s16(); wcam.ez = s16();
        w_camera_rest();
#if !(defined(UB_DEVICE) && UB_DEVICE)
        { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_W_DBG"); dbg = e ? atoi(e) : 0; }
          if (dbg > 0) { dbg--; printf("[w] eye %.0f %.0f %.0f  f %.2f %.2f %.2f  u %.2f %.2f %.2f  focal %.0f near %.0f fog %.0f-%.0f vp %d %d %d %d pg %d/%d\n",
              wcam.ex, wcam.ey, wcam.ez, wcam.f[0], wcam.f[1], wcam.f[2], wcam.u[0], wcam.u[1], wcam.u[2], wcam.focal, wcam.near_, wcam.fog0, wcam.fog1, vpx0, vpy0, vpw, vph, pg_double, pg_draw); } }
#endif
        break;
    }
    case CMD_W_DRAW: {
        const unsigned first = a16(), count = a16();
#if !(defined(UB_DEVICE) && UB_DEVICE)
        const uint32_t t0 = w_tm_tris, d0 = copro_work.dots;
#endif
        w_frame_slots(); wsf_prepare(); wg_step();
        w_draw(first, count);
#if !(defined(UB_DEVICE) && UB_DEVICE)
        { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_W_DBG"); dbg = e ? atoi(e) : 0; }
          if (dbg > 0) { dbg--;
            printf("[w] draw vp %d %d %d %d zb %d zaddr %06X pg %d/%d: %u+%u: %u dots, %u triangles; eye %.0f %.0f %.0f f %.2f %.2f %.2f\n", vpx0, vpy0, vpw, vph, zb_base != 0, (unsigned)zbuf_addr, pg_double, pg_draw, first, count, (unsigned)(copro_work.dots - d0), (unsigned)(w_tm_tris - t0), wcam.ex, wcam.ey, wcam.ez, wcam.f[0], wcam.f[1], wcam.f[2]); } }
#endif
        break;
    }
    case CMD_W_SKY: {
        const uint8_t ns = a8(), ng = a8(), ss = a8(), gs = a8();
        uint8_t *const cols = mem_ptr(W_SCRATCH + 4096);
        for (unsigned i = 0; i < (unsigned)ns + ng; i++) { const uint8_t b = a8(); if (cols) cols[i] = b; }
        if (cols) w_sky(ns, ng, ss, gs, cols);
        break;
    }
    case CMD_W_RAY: {
        float o[3], d[3];
        for (int k = 0; k < 3; k++) o[k] = s16();
        for (int k = 0; k < 3; k++) d[k] = s16();
        const float maxd = a16(); const unsigned first = a16(), count = a16(); const uint8_t ns = a8();
        w_ray(o, d, maxd, first, count, ns);
        break;
    }
    case CMD_W_PROJECT: {
        const uint8_t n = a8();
        for (unsigned i = 0; i < n; i++) {
            const float x = s16(), y = s16(), z = s16();
            wv_t c; w_view(x, y, z, &c);
            if (c.z < wcam.near_) { out_int(-32768, 2, true); out_int(-32768, 2, true); out_int(0, 2, false); continue; }
            const float sx = wcam.cx + c.x * wcam.focal / c.z, sy = wcam.cy - c.y * wcam.focal / c.z;
            out_int((int64_t)lroundf(sx < -32000 ? -32000 : sx > 32000 ? 32000 : sx), 2, true);
            out_int((int64_t)lroundf(sy < -32000 ? -32000 : sy > 32000 ? 32000 : sy), 2, true);
            out_int((int64_t)lroundf(c.z > 65535 ? 65535 : c.z), 2, false);
        }
        break;
    }
    case CMD_W_MODELS: {
        const uint8_t n = a8();
        for (unsigned i = 0; i < n; i++) {
            const uint8_t id = a8(); const int x = s16(), y = s16(), z = s16();
            const uint8_t yaw = a8(), pitch = a8(), roll = a8(); const unsigned sc = a16(); const uint8_t fl = a8(), set = a8();
            w_rec = set < 8 ? mem_ptr(W_REC_MEM + set * 256u) : 0;
            w_model(id, (float)x, (float)y, (float)z, yaw, pitch, roll, sc / 256.f, fl & (WF_FOG | WF_TWO));
            w_rec = 0;
        }
        break;
    }
    case CMD_W_RECOLOUR: {
        const uint8_t set = a8(), n = a8();
        uint8_t *m = set < 8 ? mem_ptr(W_REC_MEM + set * 256u) : 0;
        if (m) for (int c = 0; c < 256; c++) m[c] = (uint8_t)c;   // (a set starts as no change)
        for (unsigned i = 0; i < n; i++) { const uint8_t from = a8(), to = a8(); if (m) m[from] = to; }
        break;
    }
    case CMD_W_PARTS: {
        const uint8_t n = a8();
        pg_cur = w_page();
        for (unsigned i = 0; i < n; i++) {
            const int x = s16(), y = s16(), z = s16(); const uint8_t c = a8(), sz = a8();
            w_part((float)x, (float)y, (float)z, sz * 0.5f, c);
        }
        pg_cur = -1;
        break;
    }
    case CMD_W_LINES: {
        const uint8_t n = a8();
        pg_cur = w_page();
        for (unsigned i = 0; i < n; i++) {
            float a[3], b[3];
            for (int k = 0; k < 3; k++) a[k] = s16();
            for (int k = 0; k < 3; k++) b[k] = s16();
            w_line(a, b, a8());
        }
        pg_cur = -1;
        break;
    }
    case CMD_W_PATH: {
        const uint8_t pth = a8(); const unsigned first = a16(); const uint8_t n = a8();
        for (unsigned i = 0; i < n; i++)
            for (unsigned k = 0; k < 10; k++) {
                const uint8_t b = a8();
                uint8_t *q = pth < PATH_MAX && first + i < PATH_PTS ? mem_ptr(PATH_MEM + pth * 16384u + (first + i) * 10u + k) : 0;
                if (q) *q = b; else flags |= COPRO_ST_OVF;
            }
        if (pth < PATH_MAX && first + n > path_n[pth]) path_n[pth] = (uint16_t)(first + n > PATH_PTS ? PATH_PTS : first + n);
        break;
    }
    case CMD_W_PMODEL: {
        const uint8_t id = a8(), pth = a8(); const unsigned sp = a16(); const int d = s16(), up = s16();
        const uint8_t yaw = a8(), pitch = a8(), roll = a8(); const unsigned sc = a16(); const uint8_t fl = a8();
        wpath_t o;
        if (!w_path_at(pth, sp, (float)d, (float)up, (fl & 8) != 0, &o)) break;
        const uint8_t hy = (uint8_t)lroundf(o.head * (256.f / 6.28318531f)), hr = (uint8_t)lroundf(o.roll * (256.f / 6.28318531f));
        w_model(id, o.x, o.y, o.z, (uint8_t)(hy + yaw), pitch, (uint8_t)(roll - hr), sc / 256.f, fl & (WF_FOG | WF_TWO));
        break;
    }
    case CMD_W_PCAMERA: {
        const uint8_t pth = a8(); const unsigned sp = a16(); const int d = s16(), up = s16(), back = s16();
        const unsigned yaw = a16(), pitch = a16(); const uint8_t rm = a8();
        const unsigned focal = a16(), nr = a16(), f0 = a16(), f1 = a16(); const uint8_t haze = a8();
        wpath_t o;
        const bool ok = w_path_at(pth, sp, (float)d, (float)up, true, &o);
#if !(defined(UB_DEVICE) && UB_DEVICE)
        { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_W_DBG"); dbg = e ? atoi(e) : 0; }
          if (dbg > 0) { dbg--; printf("[w] pcamera path %u (%u points) s %u d %d: %s %.0f %.0f %.0f head %.2f\n", pth, pth < PATH_MAX ? path_n[pth] : 0, sp, d, ok ? "at" : "NO PATH", o.x, o.y, o.z, o.head); } }
#endif
        if (!ok) break;
        const float k = 6.28318531f / 65536.f;
        const float a = o.head + yaw * k, p = pitch * k, q = o.roll * rm / 255.f;
        wcam.ex = o.x - o.f[0] * back; wcam.ey = o.y - o.f[1] * back; wcam.ez = o.z;
        wcam.focal = focal < 1 ? 1 : focal; wcam.near_ = nr < 1 ? 1 : nr; wcam.fog0 = f0; wcam.fog1 = f1; wcam.haze = haze;
        const float ca = cosf(a), sa = sinf(a), cp = cosf(p), spp = sinf(p), cq = cosf(q), sq = sinf(q);
        const float fv[3] = { ca * cp, sa * cp, spp }, r0[3] = { sa, -ca, 0 }, u0[3] = { -ca * spp, -sa * spp, cp };
        for (int i = 0; i < 3; i++) { wcam.f[i] = fv[i]; wcam.r[i] = r0[i] * cq + u0[i] * sq; wcam.u[i] = u0[i] * cq - r0[i] * sq; }
        wcam.cx = vpx0 + vpw * 0.5f; wcam.cy = vpy0 + vph * 0.5f;
        break;
    }
    case CMD_W_SPRITE: {
        const uint8_t slot = a8(); const int x = s16(), y = s16(), z = s16(); const unsigned hs = a16();
        const uint8_t key = a8(), fl = a8();
        w_sprite(slot, (float)x, (float)y, (float)z, (float)hs, (fl & 1) ? key : -1, fl & WF_FOG);
        break;
    }
    case CMD_W_PSPRITE: {
        const uint8_t slot = a8(), pth = a8(); const unsigned sp = a16(); const int d = s16(), up = s16(); const unsigned hs = a16();
        const uint8_t key = a8(), fl = a8();
        wpath_t o;
        if (w_path_at(pth, sp, (float)d, (float)up, (fl & 8) != 0, &o)) w_sprite(slot, o.x, o.y, o.z, (float)hs, (fl & 1) ? key : -1, fl & WF_FOG);
        break;
    }
    case CMD_W_MODEL: {
        const uint8_t id = a8();
        const int x = s16(), y = s16(), z = s16();
        const uint8_t yaw = a8(), pitch = a8(), roll = a8();
        const unsigned sc = a16(); const uint8_t fl = a8();
        w_model(id, (float)x, (float)y, (float)z, yaw, pitch, roll, sc / 256.f, fl & (WF_FOG | WF_TWO));
#if !(defined(UB_DEVICE) && UB_DEVICE)
        { static int dbg = -1; if (dbg < 0) { const char *e = getenv("CPCSE_W_DBG"); dbg = e ? atoi(e) * 4 : 0; }
          if (dbg > 0) { dbg--; const uint8_t *m = model_mem(id); wv_t c; w_view((float)x, (float)y, (float)z, &c);
            printf("[w] model %u at %d %d %d yaw %u sc %u nv %u nf %u: camera %.0f %.0f %.0f\n", id, x, y, z, yaw, sc, m ? m[MD_NV] : 0, m ? m[MD_NF] : 0, c.x, c.y, c.z); } }
#endif
        break;
    }
    // ---- a world brought in as the eye moves (copro_terrain.inc)
    case CMD_WT_DEF: case CMD_WT_TILE: case CMD_WT_EYE: case CMD_WT_DRAW: case CMD_WT_NEED: case CMD_WT_HEIGHT: case CMD_WT_PALETTE:
    case CMD_W_ORIGIN: case CMD_WS_DEF: case CMD_WS_NEED: case CMD_WS_PUT: case CMD_WS_DRAW: case CMD_WS_HIT: wt_command(op); break;
    // ---- the 3D world, more (copro_world2.inc)
    case CMD_TEX_MIP: { const uint8_t slot = a8(), key = a8(); tex_mip(slot, key == 255 ? -1 : key); break; }
    case CMD_TEX_ANIM: { const uint8_t slot = a8(), n = a8(), fps = a8(); if (slot < TEXS_MAX) { tan_n[slot] = n; tan_fps[slot] = fps; } break; }
    case CMD_TEX_SCROLL: { const uint8_t slot = a8(); const int du = s16(), dv = s16(); if (slot < TEXS_MAX) { tsc_du[slot] = (int16_t)du; tsc_dv[slot] = (int16_t)dv; } break; }
    case CMD_DRAW_MODE: d2_mode = a8(); break;
    case CMD_LIST_BEGIN: { const uint8_t id = a8(); if (id < LIST_MAX) { list_rec = id; list_len[id] = 0; } else flags |= COPRO_ST_OVF; break; }
    case CMD_LIST_END: list_rec = -1; break;
    case CMD_LIST_RUN: {
        const uint8_t id = a8();
        if (id >= LIST_MAX || list_running) break;
        const uint8_t *lm = mem_ptr(LIST_MEM + (uint32_t)id * LIST_SIZE);
        if (!lm) break;
        list_running = true;
        const uint32_t save_at = arg_at;
        uint32_t i = 0;
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
        double us = 0;
#endif
        while (i + 3 <= list_len[id]) {
            const uint8_t sop = lm[i];
            const uint32_t sl = (uint32_t)(lm[i + 1] | lm[i + 2] << 8);
            if (i + 3 + sl > list_len[id]) break;
            arg_src = lm; arg_at = i + 3;
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
            const copro_work_t before = copro_work;
            uint8_t first[24];
            for (int k = 0; k < 24; k++) first[k] = (i + 3 + k < list_len[id]) ? lm[i + 3 + k] : 0;
            execute(sop, sl);
            if (tm_enabled()) {
                copro_work_t w;
                w.dots = copro_work.dots - before.dots; w.reads = copro_work.reads - before.reads; w.spans = copro_work.spans - before.spans;
                w.mem = copro_work.mem - before.mem; w.texels = copro_work.texels - before.texels;
                w.canvas = copro_work.canvas - before.canvas; w.pdots = copro_work.pdots - before.pdots;
                us += tm_cost(sop, first, &w);
            }
#else
            execute(sop, sl);
#endif
            arg_src = 0;
            i += 3 + sl;
        }
        arg_src = 0; arg_at = save_at;
        list_running = false;
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
        list_us = us;
#endif
        break;
    }
    case CMD_LIST_POKE: {
        const uint8_t id = a8(); const unsigned off = a16(); const uint8_t n = a8();
        uint8_t *lm = id < LIST_MAX ? mem_ptr(LIST_MEM + (uint32_t)id * LIST_SIZE) : 0;
        for (unsigned i = 0; i < n; i++) { const uint8_t b = a8(); if (lm && off + i < list_len[id]) lm[off + i] = b; else flags |= COPRO_ST_OVF; }
        break;
    }
    case CMD_W_SPRITEX: {
        const uint8_t slot = a8(); const int x = s16(), y = s16(), z = s16(); const unsigned hw = a16(), hh = a16();
        const uint8_t u0 = a8(), v0 = a8(), u1 = a8(), v1 = a8(), key = a8(), fl = a8();
        w_frame_slots(); wsf_prepare();
        w_spritex(slot, (float)x, (float)y, (float)z, (float)hw, (float)hh, u0, v0, u1, v1, (fl & 1) ? key : -1, fl & WF_FOG);
        break;
    }
    case CMD_W_PLANE: {
        const int z = s16(); const uint8_t slot = a8(), fl = a8(); const unsigned sc = a16(); const int uo = s16(), vo = s16();
        const int x0 = s16(), y0 = s16(), x1 = s16(), y1 = s16(); const uint8_t col = a8();
        w_frame_slots(); wsf_prepare();
        w_plane((float)z, slot, fl, sc / 16.f, (float)uo, (float)vo, (float)x0, (float)y0, (float)x1, (float)y1, col);
        break;
    }
    case CMD_W_SKYLAYER: {
        const uint8_t n = a8(), slot = a8(), fl = a8(); const unsigned turn = a16(); const int hor = s16(), vsc = s16(), drift = s16();
        const int8_t par = (int8_t)a8(); const uint8_t key = a8();
        if (n < SKYL_MAX) { skyl_t *L = &skyl[n]; L->slot = slot; L->flags = fl; L->turn = (uint16_t)(turn ? turn : 256); L->hor = (int16_t)hor; L->vscale = (int16_t)vsc; L->drift = (int16_t)drift; L->par = par; L->key = key; }
        break;
    }
    case CMD_W_SKYTEX: w_frame_slots(); w_skytex(); break;
    case CMD_W_OPTIONS: { const int o = a8(); wsf_on = (o & 1) != 0; c8_opt = (o & 2) != 0; c8_on = c8_opt || c8_set; break; }
    case CMD_W_COLOURS: {
        const unsigned first = a8(), n = a8();
        uint16_t *const p = (uint16_t *)(void *)mem_ptr(C8_MEM);
        uint32_t *const e = (uint32_t *)(void *)(p + 256);
        if (n && !c8_pal) for (unsigned i = 0; i < 256; i++) { p[i] = (uint16_t)c8_16(i); e[i] = e16_c8[i]; }   // (the rest stay as they were)
        for (unsigned i = first; i < first + n; i++) { const unsigned c = a16() & 0x7FFFu; if (i < 256) { p[i] = (uint16_t)c; e[i] = E16(c); } }
        c8_pal = n ? p : 0;
        break;
    }
    case CMD_W_TINT: { const uint8_t c = a8(), amt = a8(); w_tint(c, amt); break; }
    case CMD_W_DECAL: {
        const int x = s16(), y = s16(), z = s16(); const int8_t nx = (int8_t)a8(), ny = (int8_t)a8(), nz = (int8_t)a8();
        const unsigned hs = a16(); const uint8_t slot = a8(), key = a8();
        w_decal((float)x, (float)y, (float)z, nx, ny, nz, (float)hs, slot, key);
        break;
    }
    case CMD_W_GRID: { const unsigned first = a16(), count = a16(); w_grid(first, count); break; }
    case CMD_W_DRAWV: { const unsigned maxd = a16(); w_frame_slots(); wsf_prepare(); wg_step(); w_drawv((float)maxd); break; }
    case CMD_MAP_DEF: { const uint8_t w = a8(), h = a8(); const unsigned cell = a16(); const int ox = s16(), oy = s16(); map_def(w, h, (float)cell, (float)ox, (float)oy); break; }
    case CMD_MAP_WRITE: {
        const unsigned first = a16(); const uint8_t n = a8();
        for (unsigned i = 0; i < n; i++) {
            const uint8_t b = a8(); const unsigned c = first + i;
            if (map_w && c < (unsigned)(map_w * map_h)) map_c[(c / map_w) * MAP_MAXW + c % map_w] = b; else flags |= COPRO_ST_OVF;
        }
        break;
    }
    case CMD_MAP_KIND: { const uint8_t code = a8(), kind = a8(); map_kind[code] = kind; break; }
    case CMD_MAP_MOVE: {
        float x = s16(), y = s16(); const float dx = s16(), dy = s16(), r = a16();
        int hit = 0;
        if (map_w) hit = map_move(&x, &y, dx, dy, r); else { x += dx; y += dy; }
        out_int(lroundf(x), 2, true); out_int(lroundf(y), 2, true); out_int(hit, 1, false);
        break;
    }
    case CMD_MAP_SIGHT: { const float x0 = s16(), y0 = s16(), x1 = s16(), y1 = s16(); out_int(map_w ? map_sight(x0, y0, x1, y1) : 1, 1, false); break; }
    case CMD_MAP_RAY: {
        const float x = s16(), y = s16(); const unsigned an = a16(), maxd = a16();
        const float a = an * (6.28318531f / 65536.f);
        int cx = 0, cy = 0, sd = 0;
        const float t = map_w ? map_walk(x, y, cosf(a), sinf(a), (float)maxd, &cx, &cy, &sd) : -1.f;
        out_int(t < 0 ? 65535 : lroundf(t > 65534 ? 65534 : t), 2, false);
        out_int(t < 0 ? 0 : cx & 255, 1, false); out_int(t < 0 ? 0 : cy & 255, 1, false);
        out_int(t < 0 ? 0 : (map_at(cx, cy) < 0 ? 255 : map_at(cx, cy)), 1, false); out_int(sd, 1, false);
        break;
    }
    case CMD_MAP_FLOW: { const float x = s16(), y = s16(); if (map_w) map_flow(map_cx(x), map_cy(y)); break; }
    case CMD_MAP_DIRS: {
        const uint8_t n = a8();
        for (unsigned i = 0; i < n; i++) { const float x = s16(), y = s16(); out_int(map_w ? map_dir(x, y) : 255, 1, false); }
        break;
    }
    case CMD_MAP_GET: {
        const float x = s16(), y = s16();
        const int cx = map_cx(x), cy = map_cy(y), c = map_w ? map_at(cx, cy) : -1;
        out_int(cx & 255, 1, false); out_int(cy & 255, 1, false); out_int(c < 0 ? 255 : c, 1, false);
        break;
    }
    case CMD_ACT_SET: {
        const uint8_t n = a8(), slot = a8(), nfr = a8(), fps = a8();
        const int x = s16(), y = s16(), z = s16(), vx = s16(), vy = s16(), vz = s16(); const unsigned hs = a16();
        const uint8_t fl = a8(), key = a8();
        if (n < ACT_MAX) {
            act_t *A = &act[n];
            if (!A->on || A->slot != slot) A->ft = 0;
            A->on = fl & 1; A->slot = slot; A->nfr = nfr; A->fps = fps; A->flags = fl; A->key = key;
            A->x = x; A->y = y; A->z = z; A->vx = vx; A->vy = vy; A->vz = vz; A->hs = (float)hs;
        }
        break;
    }
    case CMD_ACT_VEL: { const uint8_t n = a8(); const int vx = s16(), vy = s16(), vz = s16(); if (n < ACT_MAX) { act[n].vx = vx; act[n].vy = vy; act[n].vz = vz; } break; }
    case CMD_ACT_DRAW: w_frame_slots(); wsf_prepare(); act_draw(); break;
    case CMD_ACT_GET: {
        const uint8_t n = a8();
        const act_t *A = n < ACT_MAX ? &act[n] : &act[0];
        out_int(lroundf(A->x), 2, true); out_int(lroundf(A->y), 2, true); out_int(lroundf(A->z), 2, true); out_int(A->hit, 1, false);
        break;
    }
    case CMD_PS_EMIT: {
        const int x = s16(), y = s16(), z = s16(); const uint8_t n = a8(), c = a8(), sp = a8(), life = a8(), g = a8(), sz = a8();
        ps_emit((float)x, (float)y, (float)z, n, c, sp * 2.f, life / 50.f, g * 4.f, sz);
        break;
    }
    case CMD_PS_DRAW: wsf_prepare(); ps_draw(); break;
    case CMD_WG_DEF: {
        const uint8_t g = a8(); const unsigned first = a16(), n = a16();
        if (g >= WG_MAX || first + n > WV_MAX || n > 680) { flags |= COPRO_ST_OVF; break; }
        wg_t *G = &wg[g];
        G->first = (uint16_t)first; G->n = (uint16_t)n; G->ox = G->oy = G->oz = G->tx = G->ty = G->tz = 0; G->moving = false;
        const uint8_t *src = mem_ptr(WV_MEM + first * 6u); uint8_t *dst = mem_ptr(WG_MEM + (uint32_t)g * 4096u);
        if (src && dst) for (unsigned i = 0; i < n * 6u; i++) dst[i] = src[i];
        copro_work.mem += n * 12u;
        break;
    }
    case CMD_WG_GO: {
        const uint8_t g = a8(); const int dx = s16(), dy = s16(), dz = s16(); const unsigned sp = a16();
        if (g < WG_MAX) { wg_t *G = &wg[g]; G->tx = dx; G->ty = dy; G->tz = dz; G->speed = (float)sp; G->moving = true; if (!wg_last) wg_last = w_now_us(); }
        break;
    }
    case CMD_WG_GET: {
        const uint8_t g = a8();
        wg_step();
        const wg_t *G = g < WG_MAX ? &wg[g] : &wg[0];
        out_int(G->moving, 1, false); out_int(lroundf(G->ox), 2, true); out_int(lroundf(G->oy), 2, true); out_int(lroundf(G->oz), 2, true);
        break;
    }
    // ---- the raytracer (copro_rt.inc)
    case CMD_RT_STOP: if (rt_y >= 0) { rt_y = -1; rt_us = rt_elapsed_us(); } break;
    case CMD_RT_SPHERE: {
        rs_on &= (uint8_t)~1;
        const uint8_t i = a8(); const int x = s16(), y = s16(), z = s16(), r = s16(); const uint8_t m = a8();
        if (i < RT_SPH) { rt_sph_t *const p = &rt_kept()->sph[i]; p->x = x / 256.f; p->y = y / 256.f; p->z = z / 256.f; p->r = r / 256.f; p->m = m < RT_MAT ? m : 0; }
        break;
    }
    case CMD_RT_MATERIAL: {
        rs_on &= (uint8_t)~1;
        const uint8_t i = a8(), r = a8(), g = a8(), b = a8(), re = a8();
        if (i < RT_MAT) { float *const p = rt_kept()->mat[i]; p[0] = r / 255.f; p[1] = g / 255.f; p[2] = b / 255.f; p[3] = re / 255.f; }
        break;
    }
    case CMD_RT_CAMERA: {
        rt_kept(); rs_on &= (uint8_t)~1;
        for (int k = 0; k < 3; k++) rt_cam[k] = s16() / 256.f;
        for (int k = 0; k < 3; k++) rt_tgt[k] = s16() / 256.f;
        const unsigned f = a16(); rt_fov = (f ? f : 450) / 1000.f;
        break;
    }
    case CMD_RT_LIGHT: {
        rt_kept(); rs_on &= (uint8_t)~1;
        for (int k = 0; k < 3; k++) rt_lt[k] = s16() / 256.f;
        rt_soft = a8() / 256.f; rt_amb = a8() / 255.f;
        break;
    }
    case CMD_RT_DEFAULT: rs_on &= (uint8_t)~1; rt_default(); break;
    case CMD_RT_SCENE: {
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        const uint32_t n = a16(); const float clk = s16() / 256.f;
        const int e = rs_read(mem_ptr(a), n, clk);
        const rs_t *const s = RS; const char *const w = rs_errs[e];
        rs_on = (uint8_t)((rs_on & ~1) | (e ? 0 : 1));
        copro_work.mem += n;
        out_int(e, 1, false); out_int(e ? s->err_line : s->line, 2, false); out_int(e ? s->err_at : n, 2, false); out_int(s->nobj, 1, false); out_int(s->nlight, 1, false);
        int l = 0; while (w[l]) l++;
        out_int(l, 1, false); for (int i = 0; i < l; i++) res8((uint8_t)w[i]);
        break;
    }
    case CMD_RT_VIEW: {
        rs_t *const s = RS; const unsigned asp = a16();
        s->aspect = asp ? asp / 256.f : 1.0f; s->yaw = s16(); s->pitch = s16();
        const unsigned z = a16(); s->zoom = z ? z / 256.f : 1.0f;
        const uint8_t d = a8(); s->depth = d < 1 ? 5 : d > 9 ? 9 : d;
        rs_on |= 2;
        break;
    }
    case CMD_RT_PART: { rs_t *const s = RS; for (int i = 0; i < 4; i++) s->part[i] = a16(); if (s->part[0] > 0 && s->part[1] > 0) rs_on |= 4; break; }
    case CMD_RT_PICK: case CMD_RT_WIRE: {
        rs_view_t v; v.view = a8(); v.x = s16(); v.y = s16(); v.w = a16(); v.h = a16(); v.cu = s16() * 0.01f; v.cv = s16() * 0.01f; v.k = a16() / 16.f;
        if (op == CMD_RT_PICK) {
            const int dx = s16(), dy = s16(); const float plane = s16() * 0.01f; int16_t r[6];
            out_int(rs_pick(&v, dx, dy, plane, r), 1, false);
            for (int i = 0; i < 6; i++) res16((uint16_t)r[i]);
        } else {
            const uint8_t f = a8(), n = a8(); const uint16_t c = a16(), cp = a16(), cg = a16();
            const int16_t a[4] = { (int16_t)vp_x, (int16_t)vp_y, (int16_t)vp_w, (int16_t)vp_h };   // (its lines end at the view's edges)
            vp_x = v.x; vp_y = v.y; vp_w = v.w; vp_h = v.h; resolve_viewport();
            rs_wire(&v, f, n, c, cp, cg);
            vp_x = a[0]; vp_y = a[1]; vp_w = a[2]; vp_h = a[3]; resolve_viewport();
        }
        break;
    }
    case CMD_RT_TARGET: { const uint8_t t = a8(); rt_target = t > 6 ? 0 : t; break; }
    case CMD_RT_PALETTE: { const uint8_t m = a8(); for (int i = 0; i < 16; i++) { const uint8_t c = a8(); if (m < 3) rt_inks[m][i] = c % 27; } break; }
    case CMD_RT_DRAW: {
        const int x = s16(), y = s16(), w = s16(), h = s16(); const uint8_t rays = a8(), step = a8();
        rt_start(x, y, w, h, rays, step);
        break;
    }
    case CMD_RT_PROGRESS: res16((uint16_t)(rt_y >= 0 ? rt_rows_done : 65535)); vout_real((double)rt_elapsed_us() / 1e6); break;
    case CMD_RT_STATUS: out_int(rt_y >= 0 ? rt_rows_done : 65535, 2, false); out_int(rt_elapsed_us(), 4, false); break;

    case CMD_GFX_SCROLL_XY: {
        const uint8_t layer = a8(); const int x = s16(), y = s16();
        if (layer) { scr_bx = x & 511; scr_by = y & 511; } else { scr_ax = x & 2047; scr_ay = y & 511; }
        if (!pg_double) { v9990_lock(); apply_scroll(0); v9990_unlock(); }   // double buffered: at the flip
        break;
    }

    // ---- P1: tiles and hardware sprites
    case CMD_P_SETUP: p1_setup(); break;
    case CMD_P_SHAPE: {
        const uint8_t layer = a8() & 1; const unsigned first = a16(); const uint8_t id = a8();
        if (id >= SPR_MAX || !spr[id].defined) { flags |= COPRO_ST_OVF; break; }
        const int pw = (spr[id].w + 7) / 8, ph = (spr[id].h + 7) / 8;
        v9990_lock();
        for (int y = 0; y < ph * 8; y++)
            for (int x = 0; x < pw * 8; x++) {
                const unsigned pat = first + (unsigned)((y >> 3) * pw + (x >> 3));
                if (pat > (layer ? 8191u : 4095u)) continue;
                nib_write(p1_pat(layer, (int)pat, y & 7) + ((x & 7) >> 1), x, shape_dot(id, x, y));
            }
        v9990_unlock();
        break;
    }
    case CMD_P_NAMES: {
        const uint8_t layer = a8() & 1, col = a8(), row = a8(), n = a8();
        for (unsigned i = 0; i < n; i++) { const unsigned pat = a16(); v9990_lock(); p1_name(layer, col + (int)i, row, pat); v9990_unlock(); }
        break;
    }
    case CMD_P_FILL: {
        const uint8_t layer = a8() & 1, col = a8(), row = a8(), w = a8(), h = a8(); const unsigned pat = a16();
        v9990_lock();
        for (int y = 0; y < h && y < 64; y++) for (int x = 0; x < w && x < 64; x++) p1_name(layer, col + x, row + y, pat);
        v9990_unlock();
        break;
    }
    case CMD_P_TEXT: {
        const uint8_t layer = a8() & 1, col = a8(), row = a8(), n = a8();
        for (unsigned i = 0; i < n; i++) { const uint8_t ch = a8(); v9990_lock(); p1_name(layer, col + (int)i, row, ch); v9990_unlock(); }
        break;
    }
    case CMD_H_SHAPE: {
        const uint8_t n = a8(), id = a8();
        if (id >= SPR_MAX || !spr[id].defined) { flags |= COPRO_ST_OVF; break; }
        v9990_lock();
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) nib_write(hs_pat(n, y) + (x >> 1), x, shape_dot(id, x, y));
        v9990_unlock();
        break;
    }
    case CMD_H_SPR: {
        const uint8_t n = a8(), pat = a8(); const int x = s16(), y = s16(); const uint8_t fl = a8();
        if (n >= HSPR_MAX) { flags |= COPRO_ST_OVF; break; }
        hs_x[n] = (int16_t)(x < -16 ? -16 : x > 1007 ? 1007 : x);
        hs_y[n] = (int16_t)(y < -16 ? -16 : y > 239 ? 239 : y);
        hs_on[n] = !(fl & 0x80);
        hs_attr[n] = (uint8_t)((fl & 4 ? 0x20 : 0) | (fl & 0x80 ? 0x10 : 0) | (fl & 3) << 6);
        v9990_lock();
        v9990_vram_write(P1_SPAT + n * 4u + 1, pat);
        hs_write(n);
        v9990_unlock();
        break;
    }
    case CMD_H_HIT: { const uint8_t a = a8(); const uint8_t b = a8(); out_int(hs_hit(a, b) ? 1 : 0, 1, false); break; }
    case CMD_H_VEL: {
        const uint8_t n = a8(); const int dx = s16(), dy = s16(), x0 = s16(), y0 = s16(), x1 = s16(), y1 = s16();
        if (n >= HSPR_MAX) { flags |= COPRO_ST_OVF; break; }
        hs_vx[n] = (int16_t)dx; hs_vy[n] = (int16_t)dy;
        hs_bx0[n] = (int16_t)x0; hs_by0[n] = (int16_t)y0; hs_bx1[n] = (int16_t)x1; hs_by1[n] = (int16_t)y1;
        break;
    }
    case CMD_H_MOVE:
        v9990_lock();
        for (int n = 0; n < HSPR_MAX; n++) {
            if (!hs_vx[n] && !hs_vy[n]) continue;
            if (hs_vx[n]) hs_x[n] = obj_step(hs_x[n], &hs_vx[n], hs_bx0[n], hs_bx1[n]);
            if (hs_vy[n]) hs_y[n] = obj_step(hs_y[n], &hs_vy[n], hs_by0[n], hs_by1[n]);
            hs_write(n);
        }
        v9990_unlock();
        break;

    // ---- the text console
    case CMD_CON_SET: {
        const uint8_t on = a8(), mode = a8();
        con_on = on != 0;
        con_mode = mode > 2 ? 1 : mode;
        if (con_on) {
            fd_resolve();
            if (fd_vram && fd_bpp == 4 && fd_lb >= 256) {   // (B3) a line at a time: 256 bytes of 0
                for (int y = 0; y < 212; y++) {
                    const uint32_t l = (uint32_t)(y & fd_hm) * (uint32_t)fd_lb;
                    fill_run(fd_at(l), 0, 128);     // the even bytes, one run in VRAM0
                    fill_run(fd_at(l + 1), 0, 128); // the odd ones in VRAM1
                }
                copro_work.dots += 512u * 212u;
            } else {
                v9990_lock();
                for (int y = 0; y < 212; y++) for (int x = 0; x < 512; x++) wput(x, y, 0);
                v9990_unlock();
            }
            con_fill(0, CON_W - 1, 0, CON_H - 1, 0);
        }
        break;
    }
    case CMD_CON_CHAR: {
        const uint8_t col = a8(), row = a8(), ch = a8(), pen = a8(), paper = a8();
        if (!con_on || col >= con_cols() || row >= CON_H) break;
        con_ch[row][col] = ch; con_pen[row][col] = pen & 15; con_paper[row][col] = paper & 15;
        con_cell(col, row, false);
        break;
    }
    case CMD_CON_SCROLL: {
        const uint8_t l = a8(), r = a8(), t = a8(), b = a8(); const int8_t n = (int8_t)a8(); const uint8_t paper = a8();
        if (con_on) con_scroll(l, r, t, b, n, paper);
        break;
    }
    case CMD_CON_CLEAR: {
        const uint8_t l = a8(), r = a8(), t = a8(), b = a8(), paper = a8();
        if (con_on) con_fill(l, r, t, b, paper);
        break;
    }
    case CMD_CON_CURSOR: {
        const uint8_t col = a8(), row = a8(), on = a8();
        if (con_on) con_cell(col, row, on != 0);
        break;
    }

    // ---- card memory
    case CMD_MEM_WRITE: {
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        if ((a & 0xFFFFFF) < TEXS_MEM + TEXS_MAX * 16384u && (a & 0xFFFFFF) + 0x10000u > TEXS_MEM) texc_forget();
        const uint16_t n = a16();
        const uint32_t m = n < len - 5 + 1 ? n : len - 5 + 1;
        texv_wrote(a, m);
        uint8_t *p = m ? mem_ptr(a) : 0, *e = m ? mem_ptr(a + m - 1) : 0;
        if (p && e == p + m - 1) {               // one block of card memory: straight from the queue,
            const uint32_t at = arg_at & (CMDQ_SIZE - 1);   // as words (PSRAM a byte at a time is a
            const uint32_t first = m < CMDQ_SIZE - at ? m : CMDQ_SIZE - at;   // transfer each)
            put_strided(p, &cmdq[at], 1, (int)first);
            if (m > first) put_strided(p + first, &cmdq[0], 1, (int)(m - first));
            arg_at += m;
            copro_work.mem += m;
        } else for (uint32_t i = 0; i < m; i++) mem_wr8(a + i, a8());
        break;
    }
    case CMD_SONG_SPACE: {
        const uint32_t n = a16();
        if (!a8()) { song_stop(); song_put = 0; }
        const uint32_t at = song_put + n <= 0x280000u ? 0x100000u + song_put : 0;   // (room left to unpack)
        if (at) song_put += n;
        res8((uint8_t)at); res8((uint8_t)(at >> 8)); res8((uint8_t)(at >> 16));
        break;
    }
    case CMD_SONG_PLAY: case CMD_INFLATE: {     // (programs' card memory: &080000-&37FFFF)
        uint32_t v[3] = { 0, 0, 0 };
        for (int i = 0; i < (op == CMD_INFLATE ? 3 : 2); i++) { v[i] = a8(); v[i] |= (uint32_t)a8() << 8; v[i] |= (uint32_t)a8() << 16; }
        if (op == CMD_SONG_PLAY && !v[1]) { v[0] = 0x100000u; v[1] = song_put; }
        const bool ok = v[0] >= 0x80000u && v[1] && v[1] < 0x300000u && v[0] + v[1] <= 0x380000u;
        if (op == CMD_SONG_PLAY) {
            res8((uint8_t)(ok ? song_start(mem_ptr(v[0]), v[1], mem_ptr(v[0]) + (0x380000u - v[0])) : SONG_BAD));
        } else {
            const uint32_t n = ok && v[2] >= 0x80000u && v[2] < 0x380000u ? inflate(mem_ptr(v[0]), v[1], mem_ptr(v[2]), 0x380000u - v[2]) : 0;
            res8((uint8_t)n); res8((uint8_t)(n >> 8)); res8((uint8_t)(n >> 16));
        }
        break;
    }
    case CMD_BUS_PUT: case CMD_BUS_GET: {       // (a job: copro_task does its holds)
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        cpcbus_job_t j = { .kind = op == CMD_BUS_PUT ? CPCBUS_PUT : CPCBUS_GET };
        j.cpc = a16(); j.n = a16(); j.bank = a8();
        if (op == CMD_BUS_PUT && a >= 0xFF0000u) {      // the canvas
            const uint32_t at = a & 0xFFFFu;
            j.card = canvas && at + j.n <= 0x4000u ? canvas + at : 0;
        } else if (op == CMD_BUS_PUT ? a + j.n <= hal_card_memory_size() : a >= 0x80000u && a + j.n <= 0x380000u) j.card = mem_ptr(a);
        if (!j.card) { res8(CPCBUS_BAD); break; }
        if (op == CMD_BUS_GET) texv_wrote(a, j.n);
        if (!j.n) res8(CPCBUS_OK); else { cpcbus_start(&j); bus_job = true; }
        break;
    }
    case CMD_BUS_FILL: {
        cpcbus_job_t j = { .kind = CPCBUS_FILL };
        j.cpc = a16(); j.n = a16(); j.value = a8(); j.bank = a8();
        if (!j.n) res8(CPCBUS_OK); else { cpcbus_start(&j); bus_job = true; }
        break;
    }
    case CMD_BUS_SHOW: {
        const uint8_t how = a8(), page = a8();
        if (canvas_new) { canvas_new = false; mark_all(); }
        if (!canvas) { res8(CPCBUS_BAD); break; }
        // (the CPC's picture on HDMI takes half of core 0: 16K is 115 ms then, and the Z80 does it in 92)
        if ((how & 2) && cpcvid_screen) { res8(CPCBUS_IN_USE); break; }
        cpcbus_job_t j = { .kind = CPCBUS_LIST, .bank = CPCBUS_AS_IS, .at_once = true, .list = show_list };
        show_b = how & 1; show_page = page & 0xC0; show_at = 0;
        bus_show = true;
        if (how & 2) { j.kind = CPCBUS_PUT; j.card = canvas; j.cpc = (uint16_t)(show_page << 8); j.n = 16384; bus_show = false; }
        cpcbus_start(&j);
        bus_job = true;
        break;
    }
    case CMD_BUS_LOOK: {
        const cpcbus_job_t j = { .kind = CPCBUS_LOOK, .bank = CPCBUS_AS_IS };
        bus_look = bus_job = true;
        cpcbus_start(&j);
        break;
    }
    case CMD_SONG_STOP: song_stop(); break;
    case CMD_SCOPE: {
        const unsigned kind = a16();
        const int x = s16(), y = s16(), w = s16(), h = s16();
        if (kind > 3 || !scope_set((int)kind, x, y, w, h)) flags |= COPRO_ST_OVF;
        break;
    }
    case CMD_SONG_STATUS: {
        song_info_t i;
        song_info(&i);
        res8(i.state); res8(i.kind); res8(i.pos); res8(i.length); res8((uint8_t)i.seconds); res8((uint8_t)(i.seconds >> 8));
        for (int k = 0; k < 32; k++) res8((uint8_t)i.title[k]);
        break;
    }
    case CMD_MEM_READ: {
        uint32_t a = a8(); a |= (uint32_t)a8() << 8; a |= (uint32_t)a8() << 16;
        const uint16_t n = a16();
        const uint8_t *p = n ? mem_ptr(a) : 0, *e = n ? mem_ptr(a + n - 1) : 0;
        if (p && e == p + n - 1) { for (uint32_t i = 0; i < n; i++) res8(p[i]); copro_work.mem += n; }
        else for (uint32_t i = 0; i < n; i++) res8(mem_rd8(a + i));
        break;
    }
    default: break;
    }
}

// One command: its start, then the small commands and v7's maths (exec_quick) straight from SRAM,
// the rest through the big switch in flash
#if !(defined(UB_DEVICE) && UB_DEVICE)
uint32_t copro_op_count[256];                   // (the emulator: each command run, for a demo's rate)
double copro_op_us[256];                        // (the emulator: the card's time charged to each command)
#endif
static void UB_HOT(execute)(uint8_t op, uint32_t len) {
    flags = 0;
    copro_work.cmds++;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    copro_op_count[op]++;
#endif
    resolve_viewport();
    // DRAW_MODE: 2D drawing into the hidden page only, and not clipped to the 3D viewport
    // (the world's own commands keep theirs)
    const bool w3d = op == CMD_ZBUF_CLEAR || (op >= 0x40 && op <= 0x48) || (op >= 0xCF && op <= 0xDF) || (op >= 0xE2 && op <= 0xE7)
                  || op >= 0xED || op == CMD_SET_VIEWPORT || op == CMD_W_ORIGIN || (op >= CMD_WT_DEF && op <= CMD_WS_NEED) || (op >= CMD_WS_PUT && op <= CMD_WT_PALETTE);
    const bool hid = (d2_mode & 1) && pg_double && pg_cur < 0 && !w3d;
    if (hid) pg_cur = pg_draw;
    if ((d2_mode & 2) && !w3d) { vpx0 = 0; vpy0 = 0; vpw = imgw; vph = imgh; clip_x = 0; clip_y = 0; clip_w = (unsigned)imgw; clip_h = (unsigned)imgh; }
    const uint8_t kind = is_quick[op];
    if (kind == 1) (void)exec_quick(op);
    else {
        if (!kind) place_3d();
        execute_rest(op, len);
        if (place_test) place_try();
    }
    if (hid) pg_cur = -1;
}

// The bench (the USB console, core 0; the CPC not sending): command cmd[0] with operands
// cmd[1..len-1], run n times from the command queue as execute() runs it. Results dropped.
// -> the time in 1/4 us (hal_now_cycles), the work in copro_work (zeroed first)
long long UB_HOT(copro_bench)(const uint8_t *cmd, uint32_t len, uint32_t n) {
    while (cmdq_r != cmdq_w || m_row >= 0 || rt_y >= 0 || flip_wait) copro_task();
    const uint32_t at = cmdq_r;
    for (uint32_t i = 1; i < len; i++) cmdq[(at + 2 + i) & (CMDQ_SIZE - 1)] = cmd[i];
    memset(&copro_work, 0, sizeof copro_work);
    bench_drop = true;
    const long long t0 = hal_now_cycles();
    const uint8_t op = cmd[0];                   // (read once: the bench keeps its command in PSRAM)
    for (uint32_t k = 0; k < n; k++) { arg_at = at + 3; execute(op, len - 1); }
    const long long t = hal_now_cycles() - t0;
    bench_drop = false;
    return t;
}
// the bench's canvas: card ROM `rom` in CPC screen layout, 40 characters a line
// the 3D world's own counts (the bench: faces looked at, triangles drawn, sky samples), not reset here
void copro_w_counts(uint32_t c[3]) { c[0] = w_tm_faces; c[1] = w_tm_tris; c[2] = w_tm_evals; }
// the fractal bench: rows left (-1: done) and the iterations done so far
int copro_fractal_row(void) { return m_row; }
uint32_t copro_fractal_iters(void) { return m_iters; }
int copro_tex_log2w(int slot) { return slot >= 0 && slot < TEXS_MAX ? texs_wl[slot] : -1; }
// the console's "cmd": one command as the CPC would send it, run by the main loop's own steps here -> its results
// (as many as fit in out), its time in us
uint32_t copro_console_cmd(const uint8_t *c, uint32_t len, uint8_t *out, uint32_t max, uint32_t *n, void (*step)(void)) {
    resq_r = resq_w;
    const uint64_t t0 = (uint64_t)hal_now_cycles() / 4u;
    copro_write(COPRO_P_CMD, c[0]);
    for (uint32_t i = 1; i < len; i++) copro_write(COPRO_P_DATA_IN, c[i]);
    while ((cmdq_r != cmdq_w || m_row >= 0 || rt_y >= 0) && (uint64_t)hal_now_cycles() / 4u - t0 < 60000000u) { copro_task(); step(); }
    const uint32_t us = (uint32_t)((uint64_t)hal_now_cycles() / 4u - t0);
    *n = 0;
    while (resq_r != resq_w) { const uint8_t v = resq[resq_r & (RESQ_SIZE - 1)]; if (*n < max) out[(*n)++] = v; resq_r++; }
    return us;
}
void copro_bench_canvas(uint8_t rom) { canvas = rom_canvas(rom); canvas_r1 = 40; canvas_new = true; }

// The HDMI by itself (cpcvid_auto): the V9990's picture once its display has been on for 40 ms, the CPC's
// once it has been off that long (a program setting a mode turns it off and on)
static void auto_screen(void) {
    static uint32_t since;
    const uint32_t now = (uint32_t)(hal_now_cycles() / 4);
    const bool cpc = !(v9990_get_reg(8) & 0x80);
    if (cpc == (cpcvid_screen != 0)) since = now;
    else if (now - since > 40000u) cpcvid_screen = cpc;
}

// A film's or a picture's turn (one of them is open): a piece of its work, 1 or 2 ms at the most
static volatile bool film_stop;
static uint32_t film_at;
static __attribute__((noinline)) void film_turn(void) {
    film_at = (uint32_t)hal_now_cycles();
    if (film_stop) { film_stop = false; film_close(); pict_close(); prog_close(); return; }
    if (tm_busy() || tm_scope_busy()) return;
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
    static bool turn;                           // (the model: a command that waits gets every other turn, as on the card)
    if (turn && cmdq_r != cmdq_w) { turn = false; return; }
    turn = true;
#endif
    const uint32_t us = prog_on ? prog_task(cmdq_r != cmdq_w ? 2000u : 3000u) : film_on ? film_task() : pict_on ? pict_task() : 0;
    if (us && prog_on) tm_turn_us(us);
    else if (us) tm_scope_us(us);                    // (the next command waits for it, results and STATUS don't)
}
void UB_HOT(copro_task)(void) {
    if (cpcvid_auto) auto_screen();
    if (film_on | pict_on | prog_on) film_turn();
    if (flip_wait) {                            // GFX_FLIP: nothing more until the picture has it
        // shown (the display has started a picture since) and paced by the chip's own
        // fields: 50 or 60 a second whatever rate the card's DVI output runs at
        // (with the CPC's screen on HDMI the V9990's picture is not drawn: its field alone)
        if ((v9990_display_frame() == flip_frame && !cpcvid_screen) || v9990_field() == flip_field) { executing = 1; return; }
        flip_wait = false;
        executing = 0;
    }
    if (bus_job) {                              // the CPC's bus: a hold at a time
        executing = 1;
        if (!cpcbus_step()) return;
        const int r = cpcbus_result();
        if (r && bus_show && show_at) memset(dirty[show_b], 0xFF, sizeof dirty[0]);    // (some may be written, some not)
        bus_job = bus_show = false;
        res8((uint8_t)r);
        if (bus_look) res8(cpcbus_banks == 2);
        bus_look = false;
        executing = 0;
    }
    if (sc_kind && rt_y < 0 && m_row < 0 && !tm_busy() && !tm_scope_busy()) {   // the scope: a few lines, then the commands waiting
        if (scope_turn()) { tm_scope_us(TM_SCOPE_US); v9990_touch(); }
    }
    bool rt_only = false;                       // (the raytracer's job: only RT_STATUS / RT_STOP between bands)
    if (rt_y >= 0) {
        executing = 1;
        if (tm_busy()) return;                  // (the timing model: the last band not done yet)
        resolve_viewport();
        rt_band();
        tm_charge_us(rt_band_us());
        v9990_touch();
        if (rt_y < 0) executing = 0;
        else rt_only = true;
    }
    if (!rt_only && m_row >= 0) {               // a Mandelbrot picture being drawn
        executing = 1;
        if (tm_busy()) return;                  // (the timing model: the last row not done yet)
        resolve_viewport();
        mandel_row();
        tm_charge_us(TM_FRACTAL_ROW_US(m_cols, m_row_iters, m_type));
        v9990_touch();
        if (m_row < 0) executing = 0;
        return;
    }
    while (cmdq_r != cmdq_w && m_row < 0 && !flip_wait && !bus_job) {
        if ((film_on | pict_on | prog_on) && (uint32_t)hal_now_cycles() - film_at > 12000u) film_turn();     // (3 ms since its last)
        executing = 1;
        const uint32_t at = cmdq_r;
        if (!tm_due(at)) break;                 // (the timing model: the card has not got to it yet)
        const uint8_t op = cmdq[at & (CMDQ_SIZE - 1)];
        const uint32_t len = (uint32_t)(cmdq[(at + 1) & (CMDQ_SIZE - 1)] | cmdq[(at + 2) & (CMDQ_SIZE - 1)] << 8);
        if (rt_only && op != CMD_BUS_SHOW && op != CMD_RT_STATUS && op != CMD_RT_PROGRESS && op != CMD_RT_STOP) break;
        arg_at = at + 3;
        if (list_rec >= 0 && op != CMD_LIST_END) {   // LIST_BEGIN: kept in the list, not run
            uint8_t *lm = mem_ptr(LIST_MEM + (uint32_t)list_rec * LIST_SIZE);
            uint32_t ll = list_len[list_rec];
            if (lm && ll + 3 + len <= LIST_SIZE) {
                lm[ll] = op; lm[ll + 1] = (uint8_t)len; lm[ll + 2] = (uint8_t)(len >> 8);
                for (uint32_t i = 0; i < len; i++) lm[ll + 3 + i] = cmdq[(at + 3 + i) & (CMDQ_SIZE - 1)];
                list_len[list_rec] = (uint16_t)(ll + 3 + len);
            } else flags |= COPRO_ST_OVF;
            cmdq_r = at + 3 + len;
            executing = 0;
            continue;
        }
        const uint32_t drew = copro_work.dots + copro_work.mem;   // (VRAM written: the picture changed)
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
        const copro_work_t before = copro_work;
        uint8_t first[24];                      // (the operands tm_cost looks at: up to W_RAY's 19th)
        for (int i = 0; i < 24; i++) first[i] = cmdq[(at + 3 + i) & (CMDQ_SIZE - 1)];
        execute(op, len);
        tm_charge(op, first, &before);
#else
        execute(op, len);
#endif
        if (copro_work.dots + copro_work.mem != drew) v9990_touch();
        cmdq_r = at + 3 + len;                  // the bytes are free only now
        executing = flip_wait || bus_job;       // a flip stays BUSY until it is on screen, a bus job until it is done
    }
    if (rt_y >= 0) executing = 1;
}

// The CPC's reset: nothing drawn or waited for carries over (copro_reset, from core 1, before
// core 0 runs a command again)
static void late_reset(void) {
    film_stop = film_on | pict_on | prog_on;              // (core 0 closes it)
    pg_double = false; pg_draw = 0; pg_cur = -1; flip_wait = false;
    scr_ax = scr_ay = scr_bx = scr_by = 0;
    con_on = false;
    scope_off();
    bus_job = bus_look = bus_show = false;
    canvas_quiet = false;
}
// The part of the reset that is the 3D part's memory: by core 0, before the next command that uses it (engine.h)
void copro_reset_3d(void) {
    for (int n = 0; n < HSPR_MAX; n++) { hs_on[n] = false; hs_vx[n] = hs_vy[n] = 0; }
    memset(w_su, 0, sizeof w_su); memset(w_sv, 0, sizeof w_sv);
    memset(skyl, 0, sizeof skyl); memset(act, 0, sizeof act); memset(ps, 0, sizeof ps); memset(wg, 0, sizeof wg);
    memset(ws_at, 255, sizeof ws_at);
}
// Can it be lent now? (Core 0, between commands.) Not in the middle of a job that uses it
bool copro_idle_3d(void) {
    if (sc_kind || rt_y >= 0 || bus_job) return false;
    zs_wait(); hal_dma_wait(); dma_hi = 0;
    return true;
}
