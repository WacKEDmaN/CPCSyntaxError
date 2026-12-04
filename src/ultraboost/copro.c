// copro.c - math / 3D coprocessor (see copro.h). Ported from Ultraboost v7 coprocessor.cpp.
//
// Core 1 collects a command and its operands (copro_write) and queues the complete command;
// core 0 runs it (copro_task) and queues the result bytes; core 1 puts them on the bus
// (copro_poll). Both queues have one writer and one reader.
#include "copro.h"
#include "cpcvid.h"
#include "dvi.h"                         // (DVI_OUTPUTS)

#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "bus.h"
#include "devices.h"
#include "hal.h"
#include "rom.h"
#include "v9990_port.h"

// UB_HOT: the innermost drawing loops run from SRAM. The XIP cache is shared by the flash (the
// code) and the PSRAM (VRAM, the Z-buffer, textures): streaming those pushed the code out of the
// cache, a miss a few dots (measured on the card). UB_NOLIB: and no loop turned into a call to
// the library's memset (in flash).
#if defined(UB_DEVICE) && UB_DEVICE
#define UB_HOT(name) __not_in_flash_func(name)
#define UB_HOTDATA __attribute__((section(".time_critical.data")))   // constant tables read by hot code
#define UB_NOLIB __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
#define UB_HOT(name) name
#define UB_HOTDATA
#define UB_NOLIB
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
static uint8_t  cur_hdr[16];                    // the header of a variable-length command
static uint32_t cur_start;                      // its place in cmdq
static uint8_t  status_q;                       // QFULL, sticky until reset
static int      staged_status = -1;

// state (core 0, except the canvas, which core 1 sets)
static uint32_t zbuf_addr = 0x280000, tex_addr = 0x300000;
static bool zr_all;                             // (below: the Z-buffer's part to clear)
bool copro_zbuf_full;                           // (the bench: every ZBUF_CLEAR a full one)
static uint8_t  tex_w_log2 = 5, tex_h_log2 = 5;
static int16_t  vp_x, vp_y, vp_w, vp_h;         // vp_w = 0: the whole V9990 image
static uint8_t *volatile canvas;                // a card ROM slot, or none
static uint16_t canvas_ma = 0x3000;             // screen start (R12/R13) of the canvas
static uint8_t  canvas_r1 = 40;                 // characters a line
static uint8_t  out_format;                     // CMD_SET_FORMAT (core 0)
static volatile bool canvas_new;               // core 1 changed the canvas: all of it is new

static void ext_reset(void);                    // sprites, objects, the Mandelbrot job
copro_work_t copro_work;                        // the timing model's counts (copro.h)
static bool bench_drop;                         // the bench: results dropped (nobody reads them)
static void late_reset(void);                   // pages, scroll, console, road, hardware sprites

// ---------------------------------------------------------------- operand lengths
static int fixed_len(uint8_t op) {
    switch (op) {
    case CMD_NOP: case CMD_VERSION: case CMD_ZBUF_CLEAR: case CMD_MAT_IDENTITY:
    case CMD_DEMO_BALL: case CMD_DEMO_STOP: return 0;
    case CMD_SET_VIEWPORT: return 8;
    case CMD_TEX_SIZE: return 2;
    case CMD_SCREEN: return 2;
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
    case CMD_MANDEL_RESET: case CMD_MANDEL_GET: case CMD_CANVAS_TOUCH: case CMD_DRAW_RESET: case CMD_GFX_FLIP: return 0;
    case CMD_GFX_DBUF: return 1;
    case CMD_MANDEL_ZOOM: return 5;
    case CMD_MANDEL_DRAW: return 3;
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
    case CMD_TRACK_SET: return 3;                       // header (variable)
    case CMD_ROAD_CARS: return 1;                       // header (variable)
    case CMD_ROAD_DRAW: return 8;
    case CMD_ROAD_STYLE: return 10;
    case CMD_ROAD_MOVE: return 6;
    case CMD_H_MOVE: return 0;
    case CMD_I2C_SETUP: case CMD_SPI_CS: return 2;
    case CMD_I2C_XFER: return 5;                        // header (variable)
    case CMD_SPI_SETUP: case CMD_SPI_READ: return 3;
    case CMD_SPI_WRITE: case CMD_SPI_XFER: return 2;    // header (variable)
    case CMD_VMATH: return 4;                           // header (variable)
    case CMD_MODEL_UV: return 3;                        // header (variable)
    case CMD_TEX_DEF: return 3;
    case CMD_TEX_GRAB: return 5;
    case CMD_TRI_PERSP: return 32;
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
    case CMD_TRACK_SET: return 3;
    case CMD_ROAD_CARS: return 1;
    case CMD_I2C_XFER: return 5;
    case CMD_SPI_WRITE: case CMD_SPI_XFER: return 2;
    case CMD_VMATH: return 4;
    case CMD_MODEL_UV: return 3;
    default: return 0;
    }
}
static uint32_t vmath_inputs(int fn, int d, uint32_t n);
static uint32_t var_total(int op, const uint8_t *h) {
    switch (op) {
    case CMD_MEM_WRITE: return 5u + (uint32_t)(h[3] | h[4] << 8);
    case CMD_FONT_WRITE: return 3u + (h[2] ? h[2] : 256u) * 8u;
    case CMD_SPR_ROW: return 3u + h[2];
    case CMD_GTEXT: return 11u + h[10];
    case CMD_CTEXT: return 10u + h[9];
    case CMD_MODEL_DEF: return 3u + h[1] * 3u + h[2] * 2u;
    case CMD_MODEL_FACES: return 3u + h[1] * 6u;
    case CMD_P_NAMES: return 4u + h[3] * 2u;
    case CMD_P_TEXT: return 4u + h[3];
    case CMD_TRACK_SET: return 3u + h[2] * 4u;
    case CMD_ROAD_CARS: return 1u + h[0] * 6u;
    case CMD_I2C_XFER: return 5u + (uint32_t)(h[1] | h[2] << 8);
    case CMD_SPI_WRITE: case CMD_SPI_XFER: return 2u + (uint32_t)(h[0] | h[1] << 8);
    case CMD_VMATH: return 4u + 5u * vmath_inputs(h[0] & 0x7F, h[1], (uint32_t)(h[2] | h[3] << 8));
    case CMD_MODEL_UV: return 3u + h[2] * 8u;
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
#define TM_DVI_LINE_ON_US   22.5                // (at 384 MHz, both B1 pages in SRAM: the console's "dvitime")
#define TM_DVI_LINE_OFF_US  2.8
#define TM_V9990_STEP_US    1.92
#define TM_IDLE_START_US    1.0                 // a command's start, the picture still (the main loop)
// The HDMI scan-out interrupt's share of core 0 (the console's "dvistat"): the V9990's picture at
// 720x576 (as when the bench ran: its times have it in), 640x480 and 800x600; the CPC's screen,
// its lines drawn in the interrupt (24-26 us each, 14,400 a second, 17,400 at 800x600), at the
// same three. Measured on the card (2026-11-29). Every command takes longer by the difference.
#define TM_DVI_SHARE_BENCH  0.012
static double tm_dvi_share(void) {
    static const double cpc[3] = { 0.385, 0.358, 0.472 }, v9990[3] = { 0.012, 0.022, 0.025 };
    const unsigned o = cpcvid_output < 3 ? cpcvid_output : 0;
    return cpcvid_screen ? cpc[o] : v9990[o];
}
// The bench (copro_timing.h) ran at 378 MHz (2026-11-26, before the HDMI change); the firmware
// runs at SYS_CLOCK_KHZ (main.c: 384 MHz). The table's times are scaled to that clock.
#define TM_BENCH_MHZ        378.0
#define TM_CARD_MHZ         384.0
// A Mandelbrot row (MANDEL_DRAW's job): NOT benched yet. About a millisecond on the card (the
// note this replaces: "24 rows a 20 ms frame is the card's pace"). Bench it and put it here.
#define TM_MANDEL_ROW_US    1000.0
static int tm_on = -1;                          // -1: not looked at yet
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
// a command just run: op, its first operand bytes, the work it did -> the card's time
static double tm_cost(uint8_t op, const uint8_t *a, const copro_work_t *w) {
    if (op == CMD_VMATH) {
        const int fn = a[0] & 0x7F;
        const unsigned n = (unsigned)(a[2] | a[3] << 8);
        if (fn == VM_MXFORMN) return COPRO_MXFORMN_US(n);
        if (fn == VM_MPROJ) return COPRO_MPROJ_US(n);
        return copro_vm_us[fn] > 0 ? copro_vm_us[fn] : COPRO_VM_US;
    }
    const double sdots = (double)w->dots + w->reads - w->pdots;
    for (unsigned i = 0; i < sizeof copro_costs / sizeof copro_costs[0]; i++)
        if (copro_costs[i].op == op) {
            const copro_cost_t *c = &copro_costs[i];
            return c->base_us + c->pdot_us * w->pdots + c->sdot_us * sdots + c->span_us * w->spans
                 + c->canvas_us * w->canvas + c->mem_us * w->mem + c->tex_us * w->texels;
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
    const double us = tm_cost(op, a, &w) * (TM_BENCH_MHZ / TM_CARD_MHZ) * (1.0 - TM_DVI_SHARE_BENCH) / (1.0 - tm_dvi_share());
    tm_until = tm_start_at + (long long)(us * 4.0);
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
// Core 0 may start the command at `at` now: its start time is due. Sets tm_start_at.
static bool tm_due(uint32_t at) {
    if (!tm_enabled()) return true;
    long long start = tm_until;
    while (tm_arr_r != tm_arr_w && tm_arr_pos[tm_arr_r % TM_ARRIVALS] != at) tm_arr_r++;   // (dropped ones)
    if (tm_arr_r != tm_arr_w && tm_arr_start[tm_arr_r % TM_ARRIVALS] > start) start = tm_arr_start[tm_arr_r % TM_ARRIVALS];
    if (hal_now_cycles() < start) return false;
    if (tm_arr_r != tm_arr_w) tm_arr_r++;
    tm_start_at = start;
    return true;
}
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
#define TM_MANDEL_ROW_US 0.0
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
    tex_w_log2 = tex_h_log2 = 5;
    vp_x = vp_y = vp_w = vp_h = 0;
    canvas = 0; canvas_ma = 0x3000; canvas_r1 = 40;
    out_format = COPRO_FMT_RAW;
    canvas_new = true;
    ext_reset();
    late_reset();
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
        cmdq_w = cur_start + 3 + cur_need;      // now core 0 may take it
    }
    cur_op = -1;
}

// A new opcode. A command still short of operands is dropped (its bytes were never handed on).
static void UB_FAST(start_command)(uint8_t op) {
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
static inline __attribute__((always_inline)) uint8_t  a8(void)  { return cmdq[arg_at++ & (CMDQ_SIZE - 1)]; }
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
static void UB_HOT(res_real_d)(double v) {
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
static void UB_HOT(out_int)(int64_t v, int bytes, bool is_signed) {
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
static int64_t UB_HOT(vec_len)(int64_t x, int64_t y, int64_t z) {
    const uint64_t sq = mag64(x) * mag64(x) + mag64(y) * mag64(y) + mag64(z) * mag64(z);
    return (int64_t)isqrt64(sq);
}

static void UB_HOT(push_matrix)(const int64_t m[4][4]) {
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) out_fix(m[r][c]);
}

static void UB_HOT(rot_matrix)(int axis, uint8_t angle) {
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
static inline __attribute__((always_inline)) uint8_t *mem_ptr(uint32_t addr) {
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
static uint8_t *fd_vram;                        // 0: not a fast mode; else VRAM's PSRAM block
static uint8_t *fd_fast;                        // the first 64K of each half in SRAM, or 0
static int fd_bpp, fd_lb, fd_wm, fd_hm;         // bits a dot, bytes a line, width - 1, height - 1
// The one-dot shortcut: 8 bits a dot and the dot in the SRAM part of VRAM (fd_at's mapping, worked
// out: logical l = y x lb + x, its byte at fast + (x & 1) x 64K + y x lb/2 + x/2 when lb is even)
static uint8_t *fd8;                            // fd_fast when that holds, else 0
static uint32_t fd8_row;                        // lb / 2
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
static inline __attribute__((always_inline)) void fd_resolve(void) {
    int b = 8, w = 256, h = 2048;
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
static void UB_NOLIB UB_HOT(fd_span)(int y, int x0, int x1, unsigned c) {
    if (x0 > x1) return;
    copro_work.dots += (uint32_t)(x1 - x0 + 1);
    copro_work.spans++;
    if (fd_bpp != 8) { for (int x = x0; x <= x1; x++) fd_put(x, y, c); return; }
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
    copro_work.dots += (uint32_t)(x1 - x0 + 1);
    copro_work.spans++;
    const uint32_t row = (uint32_t)(y & fd_hm) * (uint32_t)fd_lb;
    const int xe = x0 + (x0 & 1), xo = x0 + !(x0 & 1);
    if (xe <= x1) put_strided(fd_at(row + (uint32_t)xe), col + (xe - x0), 2, (x1 - xe) / 2 + 1);
    if (xo <= x1) put_strided(fd_at(row + (uint32_t)xo), col + (xo - x0), 2, (x1 - xo) / 2 + 1);
}
static inline void wput(int x, int y, unsigned c) {
    copro_work.dots++;
    if (fd_vram) fd_put(x, y, c); else v9990_put_dot(x, y, c);
}
static inline unsigned wget(int x, int y) { copro_work.reads++; return fd_vram ? fd_get(x, y) : v9990_get_dot(x, y); }
static int vpx0, vpy0, vpw, vph;                // the viewport, resolved for this command
// the viewport and the image, as one rectangle (resolve_viewport): x - clip_x < clip_w, ...
static int clip_x, clip_y;
static unsigned clip_w, clip_h;
static int imgw, imgh;

static uint8_t *zb_base, *tx_base;               // the Z-buffer, the v7 texture: one block each, or 0

// The v7 texture (tex_addr, TEX_SIZE) copied to SRAM, up to 16K (128 x 64 texels), as the slot
// textures are (texs_fast): its texels read at random would each be a PSRAM transfer. Copied the
// first time a span reads it, kept while the texture's address and size stay the same; dropped
// when its card memory is written (MEM_WRITE, ZBUF_CLEAR, any mem_wr8). Not copied: a texture in
// VRAM, or one the copro's own areas (fonts to texture slots), or the Z-buffer, reach into.
#define TEXV_MAX 16384u
static uint8_t texv[TEXV_MAX] __attribute__((aligned(4)));   // (shared with texs_fast's copy: texc)
static void texc_forget(void);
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
static void texv_wrote(uint32_t a, uint32_t n) {
    a &= 0xFFFFFF;
    if (texv_hi && a < texv_hi && a + n > texv_lo) texv_hi = 0;
    if (a < zr_addr + zr_w * zr_h * 2u && a + n > zr_addr) zr_all = true;
}
static void texv_fill(void) {                   // tx_base (PSRAM) -> texv
    tx_pending = false;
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
static void UB_HOT(resolve_viewport)(void) {
    fd_resolve();
    imgw = v9990_image_width();
    imgh = v9990_image_height();
    if (vp_w > 0 && vp_h > 0) { vpx0 = vp_x; vpy0 = vp_y; vpw = vp_w; vph = vp_h; }
    else { vpx0 = 0; vpy0 = 0; vpw = imgw; vph = imgh; }
    const uint32_t zn = (uint32_t)(vpw > 0 ? vpw : 0) * (uint32_t)(vph > 0 ? vph : 0) * 2u;
    zb_base = zn ? mem_ptr(zbuf_addr) : 0;
    if (zb_base && mem_ptr(zbuf_addr + zn - 1) != zb_base + zn - 1) zb_base = 0;   // not one block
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
static bool pg_double;
static int pg_draw;                             // the hidden page, drawn into
static int pg_cur = -1;
static bool flip_wait;                          // GFX_FLIP: waiting for the picture to show it
static uint32_t flip_frame, flip_field;   // the display frame and the chip field the flip came in

// GFX_SCROLL_XY: layer A (in B1 the picture) and layer B (P1), queued as one set of R#17-24
// so they change between pictures. B1 rolls within the 256-line page (R#18 R256).
static int scr_ax, scr_ay, scr_bx, scr_by;
static bool p1_now(void) { return (v9990_get_reg(6) >> 6) == 0; }
static void apply_scroll(int page) {            // inside v9990_lock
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
static void UB_HOT(pix_z)(int x, int y, uint16_t z, unsigned colour) {
    if (!in_view(x, y)) return;
    const uint32_t zo = ((uint32_t)(y - vpy0) * (uint32_t)vpw + (uint32_t)(x - vpx0)) * 2u;
    uint8_t *zp, *zq;
    if (zb_base) { zp = zb_base + zo; zq = zp + 1; }
    else { zp = mem_ptr(zbuf_addr + zo); zq = mem_ptr(zbuf_addr + zo + 1); if (!zp || !zq) return; }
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
static uint16_t zc[1024];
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
static bool UB_HOT(zc_load)(int y, int xs, int xe) {   // the span [xs, xe) of line y; false: dot by dot
    if (!zb_base || y < vpy0 || y >= vpy0 + vph || y < 0 || y >= imgh) return false;
    int lo = xs > vpx0 ? xs : vpx0, hi = xe - 1 < vpx0 + vpw - 1 ? xe - 1 : vpx0 + vpw - 1;
    if (lo < 0) lo = 0;
    if (hi >= imgw) hi = imgw - 1;
    if (lo > hi) { zc_n = 0; zc_lo = 0; zc_d0 = 1; zc_d1 = 0; return true; }   // none in view: none drawn
    if (hi - lo + 1 > 1024) return false;
    zc_lo = lo; zc_n = hi - lo + 1; zc_row = y - vpy0;
    zc_at = zb_base + ((uint32_t)(y - vpy0) * (uint32_t)vpw + (uint32_t)(lo - vpx0)) * 2u;
    get_run((uint8_t *)zc, zc_at, zc_n * 2);
    copro_work.mem += (uint32_t)zc_n * 2u;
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
static void UB_HOT(zc_store)(void) {
    if (zc_d1 < zc_d0) return;
    put_strided(zc_at + 2 * zc_d0, (const uint8_t *)zc + 2 * zc_d0, 1, 2 * (zc_d1 - zc_d0 + 1));
    zr_mark(zc_lo - vpx0 + zc_d0, zc_lo - vpx0 + zc_d1, zc_row);
    copro_work.mem += 2u * (uint32_t)(zc_d1 - zc_d0 + 1);
}

static void UB_HOT(span_flat_z)(int y, int xs, int xe, uint16_t z0, uint16_t z1, unsigned colour) {
    if (xs > xe) { int t = xs; xs = xe; xe = t; uint16_t tz = z0; z0 = z1; z1 = tz; }
    const int span = xe - xs;
    if (span <= 0) return;
    const int dz = (int)z1 - (int)z0;
    if (!fd_slow() && zc_load(y, xs, xe)) {
        for (int x = xs; x < xe; x++) {
            const int t = ((x - xs) << 8) / span;
            if (zc_test(x, (uint16_t)(z0 + ((dz * t) >> 8)))) pix(x, y, colour);
        }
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
static void UB_HOT(span_tex)(int y, int xs, int xe, bool zt, uint16_t z0, uint16_t z1,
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
static void UB_HOT(triangle)(vtx_t p1, vtx_t p2, vtx_t p3, int kind, unsigned colour) {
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

static void UB_HOT(line2d)(int x0, int y0, int x1, int y1, unsigned colour) {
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
static __attribute__((noinline)) void UB_HOT(vline)(int x, int y1, int y2, unsigned c) {
    for (int y = y1 < y2 ? y1 : y2; y <= (y1 < y2 ? y2 : y1); y++) pix(x, y, c);
}
static __attribute__((noinline)) void UB_HOT(rect_sides)(int x, int y, int w, int h, unsigned c) {
    for (int r = y; r < y + h; r++) { pix(x, r, c); pix(x + w - 1, r, c); }
}
static __attribute__((noinline)) void UB_HOT(circle)(int cx, int cy, int r, unsigned col, bool fill) {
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
static void UB_HOT(copy_block)(int sx, int sy, int dx, int dy, int w, int h) {
    if (w <= 0 || h <= 0) return;
    const bool down = dy > sy;
    uint8_t *const buf = span_run;              // (1024 dots at a time)
    for (int i = 0; i < h; i++) {
        const int row = down ? h - 1 - i : i;
        for (int c0 = 0; c0 < w; c0 += 1024) {
            const int n = w - c0 < 1024 ? w - c0 : 1024;
            for (int j = 0; j < n; j++) buf[j] = (uint8_t)get_pix(sx + c0 + j, sy + row);
            for (int j = 0; j < n; j++) pix(dx + c0 + j, dy + row, buf[j]);
        }
    }
}

// TEX_GRAB: a w x h block of the image into a texture slot (PSRAM), a row at a time: read into
// SRAM, then written in words (a byte at a time to PSRAM is a transfer each)
static void UB_HOT(grab_block)(uint8_t *t, int wl, int h, int x, int y) {
    const int w = 1 << wl;
    uint8_t *const buf = span_run;
    for (int r = 0; r < h; r++) {
        for (int c = 0; c < w; c++) buf[c] = (uint8_t)get_pix(x + c, y + r);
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
static void UB_HOT(glyph)(const uint8_t *font, uint8_t ch, int x, int y, int scale, bool v9990, const text_style_t *st) {
    uint8_t g[8];
    for (int r = 0; r < 8; r++) g[r] = font[ch * 8 + r];
    const unsigned fg = st->fg, bg = st->bg;
    const bool clear = st->clear;
    const int mode = st->mode;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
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

// a string; 13 starts a new line under the first character
static void text(int x, int y, int scale, int font, uint32_t len, bool v9990, const text_style_t *st) {
    const uint8_t *f = font_data(font);
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    const int x0 = x;
    for (uint32_t i = 0; i < len; i++) {
        const uint8_t ch = a8();
        if (ch == 13) { x = x0; y += 8 * scale; continue; }
        glyph(f, ch, x, y, scale, v9990, st);
        x += 8 * scale;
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

void copro_init(void) {                        // power-on: the fonts saved in flash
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

static void UB_HOT(spr_draw)(int id, int x, int y, int target) {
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
uint8_t *copro_scratch(void) { copro_mem_changed(); return texv; }
static const uint8_t *texs_fast(int slot) {
    const uint8_t *t = texs_data(slot);
    if (!t || texs_wl[slot] == 255) return t;
    const uint32_t n = 1u << texs_wl[slot] << texs_hl[slot];
    if (n > TEXC_MAX) return t;                 // too big for the copy: straight from PSRAM
    if (texc_slot != slot) {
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

typedef struct { float x, y, w, u, v; } pvtx_t;   // screen x y, depth w (> 0), texels u v

// One triangle into the V9990 image (the viewport; the page as pix() picks it): slot's
// texture (lut: each texel's dot value through it, or none), or colour when slot < 0.
// Dots whose centres are inside (top-left rule), so triangles sharing an edge meet exactly.
static void UB_HOT(tri_persp)(pvtx_t p0, pvtx_t p1, pvtx_t p2, int slot, bool ztest, const uint8_t *lut, unsigned colour) {
    const uint8_t *tex = slot >= 0 ? texs_fast(slot) : 0;
    if (slot >= 0 && (!tex || texs_wl[slot] == 255)) return;
    const int wl = tex ? texs_wl[slot] : 0, hl = tex ? texs_hl[slot] : 0;
    const int wm = (1 << wl) - 1, hm = (1 << hl) - 1;
    pvtx_t t;
    if (p1.y < p0.y) { t = p0; p0 = p1; p1 = t; }
    if (p2.y < p0.y) { t = p0; p0 = p2; p2 = t; }
    if (p2.y < p1.y) { t = p1; p1 = p2; p2 = t; }
    if (p2.y - p0.y < 1e-6f) return;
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
    for (int y = y0; y <= y1; y++) {
        const float yc = (float)y + 0.5f;
        // the long edge 0-2, and the short one (0-1 above corner 1, 1-2 below)
        const float ta = (yc - p0.y) / dyl;
        float xa = p0.x + (p2.x - p0.x) * ta;
        float ia = iw[0] + (iw[2] - iw[0]) * ta, ua = uw[0] + (uw[2] - uw[0]) * ta, va = vw[0] + (vw[2] - vw[0]) * ta;
        float xb, ib, ub, vb;
        if (yc < p1.y) {
            const float dy = p1.y - p0.y, tb = dy > 1e-6f ? (yc - p0.y) / dy : 1.0f;
            xb = p0.x + (p1.x - p0.x) * tb;
            ib = iw[0] + (iw[1] - iw[0]) * tb; ub = uw[0] + (uw[1] - uw[0]) * tb; vb = vw[0] + (vw[1] - vw[0]) * tb;
        } else {
            const float dy = p2.y - p1.y, tb = dy > 1e-6f ? (yc - p1.y) / dy : 0.0f;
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
        const float di = (ib - ia) / span, du = (ub - ua) / span, dv = (vb - va) / span;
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
static int clip_ymax = 1 << 30;                 // the road: nothing drawn from this line down
static void tspan(int target, int y, int x0, int x1, unsigned c) {
    if (y >= clip_ymax) return;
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
    static float rx[MODEL_VMAX], ry[MODEL_VMAX], rz[MODEL_VMAX], wv[MODEL_VMAX];   // static: core 0 only, and its stack is small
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
    static int order[MODEL_FMAX];
    int n = 0;
    static float depth[MODEL_FMAX];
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
            static uint8_t lut[256];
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

// ---------------------------------------------------------------- pseudo-3D road (ROAD_*)
// The classic segment road (a projection a segment, nearest first, each clipped below the
// last one drawn so a crest hides what is behind it), drawn whole each frame, with solid
// models standing along it and on it. World units: a segment is 200 long, the road 2000 wide
// each side of its middle, the eye 1000 up, the view 100 degrees across.
#define ROAD_MAX     1024
#define ROAD_MEM     0x4D0000u                  // the track: curve hill object objx, 4 bytes a segment
#define ROAD_SCRATCH 0x4E0000u                  // the canvas drawn here first (16K)
#define ROAD_CARMAX  16
#define SEG_LEN      200.f
#define ROAD_W       2000.f
#define CAM_H        1000.f
#define CAM_D        0.84f
#define MODEL_WORLD  1600.f                     // world units in 128 model units
static int road_len;
static int16_t road_y[ROAD_MAX];
static uint8_t road_style[2][9];                // sky haze grass1 grass2 rumble1 rumble2 road1 road2 lane
typedef struct { uint16_t seg; uint8_t frac; int8_t x; uint8_t model, speed; int8_t rel; } rcar_t;
static rcar_t rcars[ROAD_CARMAX];
static int rcar_n;

// a model drawn as it is now, no last drawing kept (flat: no perspective of its own), solid
// or wireframe, in its colours (wireframe: colour)
static void model_put(int id, int target, uint8_t ax, uint8_t ay, uint8_t az, int cx, int cy, int size, unsigned colour) {
    uint8_t *m = model_mem(id);
    if (!m || !m[MD_NV] || size <= 0) return;
    const float sx = sin_table[ax] / 255.f, cxr = sin_table[(ax + 64) & 0xFF] / 255.f;
    const float sy = sin_table[ay] / 255.f, cyr = sin_table[(ay + 64) & 0xFF] / 255.f;
    const float sz = sin_table[az] / 255.f, czr = sin_table[(az + 64) & 0xFF] / 255.f;
    const float xs = (float)target_aspect(target), sc = size / 128.f;
    static float rx[MODEL_VMAX], ry[MODEL_VMAX], rz[MODEL_VMAX];   // static: core 0 only
    int px[MODEL_VMAX], py[MODEL_VMAX];
    const int nv = m[MD_NV];
    for (int v = 0; v < nv; v++) {
        const float x0 = (int8_t)m[MD_VERTS + 3 * v], y0 = (int8_t)m[MD_VERTS + 3 * v + 1];
        const float z0 = (int8_t)m[MD_VERTS + 3 * v + 2];
        const float y1 = y0 * cxr - z0 * sx, z1 = y0 * sx + z0 * cxr;
        const float x2 = x0 * cyr + z1 * sy, z2 = z1 * cyr - x0 * sy;
        const float x3 = x2 * czr - y1 * sz, y3 = x2 * sz + y1 * czr;
        rx[v] = x3; ry[v] = y3; rz[v] = z2;
        px[v] = clamp16(cx + x3 * sc * xs); py[v] = clamp16(cy + y3 * sc);
    }
    if (!m[MD_NF]) {
        for (int e = 0; e < m[MD_NE]; e++) {
            const int a = m[MD_EDGES + 2 * e], b = m[MD_EDGES + 2 * e + 1];
            if (a < nv && b < nv) tline(target, px[a], py[a], px[b], py[b], colour);
        }
        return;
    }
    static int order[MODEL_FMAX];
    int n = 0;
    static float depth[MODEL_FMAX];
    for (int f = 0; f < m[MD_NF]; f++) {
        const uint8_t *fc = m + MD_FACES + 6 * f;
        const int k = fc[3] == 255 ? 3 : 4;
        int qx[4], qy[4];
        float z = 0;
        for (int i = 0; i < k; i++) { const int v = fc[i] < nv ? fc[i] : 0; qx[i] = px[v]; qy[i] = py[v]; z += rz[v]; }
        if (face_area(qx, qy, k) <= 0) continue;
        depth[f] = z / k;
        int i = n++;
        while (i > 0 && depth[order[i - 1]] < depth[f]) { order[i] = order[i - 1]; i--; }
        order[i] = f;
    }
    for (int i = 0; i < n; i++) {
        const uint8_t *fc = m + MD_FACES + 6 * order[i];
        const int k = fc[3] == 255 ? 3 : 4;
        int qx[4], qy[4];
        for (int j = 0; j < k; j++) { const int v = fc[j] < nv ? fc[j] : 0; qx[j] = px[v]; qy[j] = py[v]; }
        unsigned c = target == 0 ? fc[4] : fc[5];
        if (target == 0 && m[MD_SHADE]) {
            const int a = fc[0] % MODEL_VMAX, b = fc[1] % MODEL_VMAX, d = fc[2] % MODEL_VMAX;
            const float ux = rx[b] - rx[a], uy = ry[b] - ry[a], uz = rz[b] - rz[a];
            const float vx = rx[d] - rx[a], vy = ry[d] - ry[a], vz = rz[d] - rz[a];
            float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
            if (nz > 0) { nx = -nx; ny = -ny; nz = -nz; }
            const float len = sqrtf(nx * nx + ny * ny + nz * nz);
            float lit = 0.f;
            if (len > 0) { lit = (nx * -0.40f + ny * -0.50f + nz * -0.77f) / len; if (lit < 0) lit = 0; }
            c = shade_bd8(c, 0.3f + 0.7f * lit);
        }
        poly_fill(target, qx, qy, k, c);
    }
}

typedef struct { float x, y, w, scale; int clip; bool ok; } rproj_t;
static void road_rect(int target, int x0, int y0, int x1, int y1, unsigned c) {
    for (int y = y0; y <= y1; y++) tspan(target, y, x0, x1, c);
}
static void road_quad(int target, float x1, float y1, float w1, float x2, float y2, float w2, unsigned c) {
    const int qx[4] = { (int)lroundf(x1 - w1), (int)lroundf(x1 + w1), (int)lroundf(x2 + w2), (int)lroundf(x2 - w2) };
    const int qy[4] = { (int)lroundf(y1), (int)lroundf(y1), (int)lroundf(y2), (int)lroundf(y2) };
    poly_fill(target, qx, qy, 4, c);
}
static void road_draw(int target, int seg, int frac, int pxi, int carmodel, int steer) {
    const uint8_t *trk = mem_ptr(ROAD_MEM);
    if (road_len < 4 || !trk) return;
    const bool canvas_t = target != 0;
    if (canvas_t && !canvas) return;
    const int w = canvas_t ? (160 << (target - 1)) : 256, h = canvas_t ? 200 : 212;
    const uint8_t *st = road_style[canvas_t ? 1 : 0];
    seg = ((seg % road_len) + road_len) % road_len;
    const float percent = frac / 256.f;
    uint8_t *real = canvas, *scratch = canvas_t ? mem_ptr(ROAD_SCRATCH) : 0;
    if (canvas_t) {                             // drawn in a copy: only real changes get marked
        if (!scratch) return;
        memcpy(scratch, real, 16384);
        canvas = scratch; canvas_quiet = true;
    } else pg_cur = pg_double ? pg_draw : -1;   // the V9990: the hidden page only
    const float yA = road_y[seg], yB = road_y[(seg + 1) % road_len];
    const float camY = CAM_H + yA + (yB - yA) * percent, camX = pxi * ROAD_W / 256.f;
    const float camZ = percent * SEG_LEN;       // z from the start of the player's segment
    // the sky and the haze; the road and the grass cover the rest
    clip_ymax = h;
    road_rect(target, 0, 0, w - 1, h * 3 / 10, st[0]);
    road_rect(target, 0, h * 3 / 10 + 1, w - 1, h - 1, st[1]);
    enum { DRAW_V9990 = 120, DRAW_CANVAS = 80 };
    const int draw = canvas_t ? DRAW_CANVAS : DRAW_V9990;
    static rproj_t pr[DRAW_V9990 + 2];
    float x = 0, dx = -(int8_t)trk[4 * seg] * percent;
    int maxy = h;
    for (int n = 0; n <= draw; n++) {           // where each segment's near edge falls
        const int i = (seg + n) % road_len;
        const float z = n * SEG_LEN - camZ;
        rproj_t *p = &pr[n];
        p->ok = z > 10.f;
        p->scale = p->ok ? CAM_D / z : 0;
        p->x = w / 2.f + p->scale * (x - camX) * w / 2.f;
        p->y = h / 2.f - p->scale * (road_y[i] - camY) * h / 2.f;
        p->w = p->scale * ROAD_W * w / 2.f;
        x += dx;
        dx += (int8_t)trk[4 * i];
    }
    for (int n = 0; n < draw; n++) {           // nearest first, each under the last
        const int i = (seg + n) % road_len;
        rproj_t *a = &pr[n], *b = &pr[n + 1];
        a->clip = maxy;
        if (!a->ok || !b->ok || b->y >= a->y || b->y >= maxy) continue;
        clip_ymax = maxy;
        const bool alt = (i / 3) & 1;
        const int y1 = (int)lroundf(a->y), y2 = (int)lroundf(b->y);
        road_rect(target, 0, y2 < 0 ? 0 : y2, w - 1, y1 >= h ? h - 1 : y1, alt ? st[3] : st[2]);
        const float r1 = a->w / 6.f, r2 = b->w / 6.f;
        road_quad(target, a->x, a->y, a->w + r1, b->x, b->y, b->w + r2, alt ? st[5] : st[4]);
        road_quad(target, a->x, a->y, a->w, b->x, b->y, b->w, alt ? st[7] : st[6]);
        if (alt) {                              // two lane lines (three lanes)
            const float l1 = a->w / 32.f, l2 = b->w / 32.f;
            for (int k = -1; k <= 1; k += 2)
                road_quad(target, a->x + k * a->w / 3.f, a->y, l1, b->x + k * b->w / 3.f, b->y, l2, st[8]);
        }
        maxy = y2;
    }
    pr[draw].clip = maxy;
    // what stands on and by the road, farthest first, each hidden below its segment's crest
    for (int n = draw - 1; n >= 1; n--) {
        const int i = (seg + n) % road_len;
        const rproj_t *a = &pr[n], *b = &pr[n + 1];
        if (!a->ok) continue;
        clip_ymax = a->clip;
        const uint8_t obj = trk[4 * i + 2];
        if (obj) {
            const float ox = (int8_t)trk[4 * i + 3] / 16.f * ROAD_W;
            const int size = (int)lroundf(a->scale * MODEL_WORLD * w / 2.f / (float)target_aspect(target));
            model_put(obj - 1, target, 0, 0, 0, (int)lroundf(a->x + a->scale * ox * w / 2.f), (int)lroundf(a->y), size, 0);
        }
        for (int c = 0; c < rcar_n; c++) {
            if (rcars[c].seg != i) continue;
            const float t = rcars[c].frac / 256.f;
            const float cs = a->scale + (b->scale - a->scale) * t;
            const float cxp = a->x + (b->x - a->x) * t, cyp = a->y + (b->y - a->y) * t;
            const float ox = rcars[c].x / 64.f * ROAD_W;
            const int size = (int)lroundf(cs * MODEL_WORLD * w / 2.f / (float)target_aspect(target));
            if (b->ok) model_put(rcars[c].model, target, 10, 0, 0, (int)lroundf(cxp + cs * ox * w / 2.f), (int)lroundf(cyp), size, 0);
        }
    }
    clip_ymax = 1 << 30;
    if (carmodel != 255)                        // the player's car, seen from behind and above
        model_put(carmodel, target, 24, (uint8_t)(steer * 3), 0, w / 2, h - 4,
                  (int)lroundf(w * 0.30f / (float)target_aspect(target)), 0);
    if (canvas_t) {                             // the changes into the canvas, marked
        canvas = real; canvas_quiet = false;
        for (unsigned k = 0; k < 16384; k++) if (scratch[k] != real[k]) { real[k] = scratch[k]; mark((uint16_t)k); }
    } else pg_cur = -1;
}

// the rivals driven on by speed x dt; the car the player at seg+frac, px touches (255 none) and
// the cars passed since (those that passed the player count -1)
static void road_move_cars(int dt, int sg, int fr, int px, int *hit, int *passes) {
    const long lap = (long)road_len * 256, me = road_len ? (long)(sg % road_len) * 256 + fr : 0;
    *hit = 255; *passes = 0;
    for (int i = 0; i < rcar_n && lap > 0; i++) {
        rcar_t *c = &rcars[i];
        const long p = ((long)c->seg * 256 + c->frac + (long)c->speed * dt) % lap;
        c->seg = (uint16_t)(p >> 8); c->frac = (uint8_t)p;
        long d = p - me;                        // the car's lead, the shorter way round
        if (d >= lap / 2) d -= lap;
        if (d < -lap / 2) d += lap;
        const int8_t rel = d > 0 ? 1 : -1;
        if (c->rel && rel != c->rel && labs(d) < 256 * 8) *passes += c->rel > 0 ? 1 : -1;
        c->rel = rel;
        if (*hit == 255 && labs(d) < 160 && abs(c->x * 4 - px) < 150) *hit = i;
    }
}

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
static int16_t hs_x[HSPR_MAX], hs_y[HSPR_MAX];
static bool hs_on[HSPR_MAX];
static uint8_t hs_attr[HSPR_MAX];               // the sprite table's attribute byte, X's bits apart
static int16_t hs_vx[HSPR_MAX], hs_vy[HSPR_MAX], hs_bx0[HSPR_MAX], hs_by0[HSPR_MAX], hs_bx1[HSPR_MAX], hs_by1[HSPR_MAX];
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
static uint8_t con_ch[CON_H][CON_W], con_pen[CON_H][CON_W], con_paper[CON_H][CON_W];
static int con_cols(void) { return 20 << con_mode; }
static void con_cell(int col, int row, bool cursor) {
    if (col < 0 || row < 0 || col >= con_cols() || row >= CON_H) return;
    const int scale = 4 >> con_mode, x0 = 16 + col * 6 * scale, y0 = 6 + row * 8;
    const uint8_t *g = font_ub8 + con_ch[row][col] * 8;
    const unsigned fg = cursor ? con_paper[row][col] : con_pen[row][col];
    const unsigned bg = cursor ? con_pen[row][col] : con_paper[row][col];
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

// ---------------------------------------------------------------- Mandelbrot (a job, row by row)
static double m_cx = -0.5, m_cy = 0.0, m_w = 3.0;
static int m_target = 0, m_iter = 64, m_row = -1, m_cols = 256, m_rows = 212;

static double target_aspect(int target) {     // a dot's height over its width
    if (target == 0) return 1.0;                // B1: square dots
    return target == 1 ? 0.5 : target == 2 ? 1.0 : 2.0;   // CPC modes 0, 1, 2 on a 4:3 screen
}

static void mandel_size(int target, int *cols, int *rows) {
    if (target == 0) { *cols = v9990_image_width() < 256 ? v9990_image_width() : 256; *rows = 212; }
    else { *cols = 160 << (target - 1); *rows = 200; }
}

// the colour for an escape after n iterations (n = iter: inside the set)
static unsigned mandel_colour(int n, int target) {
    if (n >= m_iter) return 0;
    if (target == 0) {                          // BD8 (G3 R3 B2): a cycle through the hues
        static const uint8_t ramp[16] = { 0x03, 0x07, 0x0B, 0x1F, 0x3E, 0x7C, 0xFC, 0xF8,
                                          0xF0, 0xE0, 0xE4, 0xE8, 0x6C, 0x2F, 0x13, 0x02 };
        return ramp[n & 15];
    }
    const int inks = target == 1 ? 15 : target == 2 ? 3 : 1;
    return (unsigned)(1 + n % inks);
}

static void mandel_row(void) {
    const int y = m_row;
    const double step = m_w / m_cols, aspect = target_aspect(m_target);
    const double ci = m_cy + (y - m_rows / 2.0) * step * aspect;
    const bool fast = step > 1e-6;              // float is enough until deep zooms
    for (int x = 0; x < m_cols; x++) {
        const double cr = m_cx + (x - m_cols / 2.0) * step;
        int n = 0;
        if (fast) {
            const float fr = (float)cr, fi = (float)ci;
            float zr = 0, zi = 0, r2 = 0, i2 = 0;
            while (n < m_iter && r2 + i2 <= 4.0f) { zi = 2 * zr * zi + fi; zr = r2 - i2 + fr; r2 = zr * zr; i2 = zi * zi; n++; }
        } else {
            double zr = 0, zi = 0, r2 = 0, i2 = 0;
            while (n < m_iter && r2 + i2 <= 4.0) { zi = 2 * zr * zi + ci; zr = r2 - i2 + cr; r2 = zr * zr; i2 = zi * zi; n++; }
        }
        tdot(m_target, x, y, mandel_colour(n, m_target));
    }
    if (++m_row >= m_rows) m_row = -1;          // done
}

static void ext_reset(void) { spr_reset(); model_reset(); texs_reset(); m_row = -1; }

// ---------------------------------------------------------------- the I2C and SPI ports
#define IO_WRITE_MAX 2048u
static bool i2c_on, spi_on;                     // set up (core 0)
// the bytes for and from the port, in card memory (SRAM is short; the CPU feeds the ports)
#define IO_BUF_MEM 0x5FA000u                    // card memory: IO_WRITE_MAX out, then COPRO_IO_READ_MAX in
#define io_wbuf (hal_card_memory() + IO_BUF_MEM)
#define io_rbuf (hal_card_memory() + IO_BUF_MEM + IO_WRITE_MAX)

static void i2c_auto(void) { if (!i2c_on) { hal_i2c_setup(100000); i2c_on = true; } }
static void spi_auto(void) { if (!spi_on) { hal_spi_setup(1000000, 0); spi_on = true; } }

// n operand bytes into io_wbuf (any past its end are read and dropped: OVF)
static uint32_t io_take(uint32_t n) {
    for (uint32_t i = 0; i < n; i++) { const uint8_t v = a8(); if (i < IO_WRITE_MAX) io_wbuf[i] = v; }
    if (n > IO_WRITE_MAX) { flags |= COPRO_ST_OVF; n = IO_WRITE_MAX; }
    return n;
}
static uint32_t io_read_n(uint32_t n) {
    if (n > COPRO_IO_READ_MAX) { flags |= COPRO_ST_OVF; n = COPRO_IO_READ_MAX; }
    return n;
}

// ---------------------------------------------------------------- the USB console (core 0)
void copro_debug(copro_debug_t *d) {
    d->queued = (cmdq_w - cmdq_r) & (CMDQ_SIZE - 1);
    d->results = resq_w - resq_r;
    d->status = (uint8_t)(staged_status < 0 ? 0 : staged_status);
    d->format = out_format;
    d->executing = executing != 0;
    d->i2c_on = i2c_on;
    d->spi_on = spi_on;
}

int copro_i2c_scan(uint8_t *found, int max) {
    int n = 0;
    i2c_auto();
    for (uint8_t a = 8; a < 120; a++)
        if (hal_i2c_xfer(a, 0, 0, 0, 0) == 0 && n < max) found[n++] = a;
    return n;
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
static void UB_NOLIB UB_HOT(vout_int)(double v) {                // a BASIC integer, rounded as BASIC rounds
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
static void UB_NOLIB UB_HOT(m_mul)(const double *a, const double *b, double *r) {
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
static void UB_NOLIB UB_HOT(m_apply)(const double *m, const double *p, double *r) {
    for (int i = 0; i < 4; i++) r[i] = m[i * 4] * p[0] + m[i * 4 + 1] * p[1] + m[i * 4 + 2] * p[2] + m[i * 4 + 3] * p[3];
}
// a point of d numbers through m: d 2/3 with w = 1 and divided by w after; d 4 as it is
static void UB_NOLIB UB_HOT(m_point)(const double *m, const double *in, int d, double *out) {
    double p[4] = { in[0], in[1], d > 2 ? in[2] : 0.0, d > 3 ? in[3] : 1.0 }, r[4];
    m_apply(m, p, r);
    if (d < 4) {
        if (r[3] == 0.0) flags |= COPRO_ST_DIV0;
        else if (r[3] != 1.0) for (int i = 0; i < 3; i++) r[i] /= r[3];
    }
    for (int i = 0; i < d; i++) out[i] = r[i];
}

// quaternions: x y z w
static void UB_NOLIB UB_HOT(q_mul)(const double *a, const double *b, double *r) {
    const double x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    const double y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    const double z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    const double w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    r[0] = x; r[1] = y; r[2] = z; r[3] = w;
}
static void UB_NOLIB UB_HOT(q_axis)(const double *axis, double deg, double *q) {
    double a[3];
    if (!v_norm(axis, a, 3)) { q[0] = q[1] = q[2] = 0.0; q[3] = 1.0; return; }
    const double h = deg * VM_DEG / 2.0, s = sin(h);
    q[0] = a[0] * s; q[1] = a[1] * s; q[2] = a[2] * s; q[3] = cos(h);
}
static void UB_NOLIB UB_HOT(q_mat)(const double *q0, double *m) {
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

static void UB_NOLIB UB_HOT(vmath_run)(int fn, int d, uint32_t n) {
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
static const uint8_t is_quick[256] UB_HOTDATA = {   // exec_quick's commands
    [CMD_ATAN2] = 1,
    [CMD_CLAMP16] = 1,
    [CMD_COS] = 1,
    [CMD_DEMO_BALL] = 1,
    [CMD_DEMO_STOP] = 1,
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
};
static bool UB_NOLIB UB_HOT(exec_quick)(uint8_t op) {
    switch (op) {
    case CMD_NOP: case CMD_DEMO_BALL: case CMD_DEMO_STOP: break;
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

static void execute_rest(uint8_t op, uint32_t len) {   // the rest (in flash), after execute's start
    switch (op) {
    case CMD_ZBUF_CLEAR: {
        const uint32_t n = (uint32_t)vpw * (uint32_t)vph * 2u, za = zbuf_addr & 0xFFFFFF;
        const bool all = zr_all;
        texv_wrote(zbuf_addr, n);
        zr_all = all;
        // just the part written since the last clear: the rest is still all 0xFFFF. Only for a
        // Z-buffer in PSRAM clear of the copro's own areas and of the v7 texture, as one block,
        // 4-aligned, an even width (rows start on whole words)
        const uint32_t tl = tex_addr & 0xFFFFFF, tn = 2u << tex_w_log2 << tex_h_log2;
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
    case CMD_SCREEN: { const uint8_t s = a8(), o = a8(); cpcvid_screen = s ? 1 : 0; cpcvid_output = o < DVI_OUTPUTS ? o : 0; break; }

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
        for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) {
            const uint16_t t = mem_rd16(tex_addr + ((uint32_t)(sy + r) * tw + (uint32_t)(sx + c)) * 2u);
            if (t != key) pix(dx + c, dy + r, t);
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

    // ---- Mandelbrot
    case CMD_MANDEL_RESET: m_cx = -0.5; m_cy = 0.0; m_w = 3.0; break;
    case CMD_MANDEL_ZOOM: {
        const int px = s16(); const int py = s16(); const uint8_t f = a8();
        const double step = m_w / m_cols;
        m_cx += (px - m_cols / 2.0) * step;
        m_cy += (py - m_rows / 2.0) * step * target_aspect(m_target);
        if (f) m_w = m_w * 16.0 / f;
        if (m_w < 1e-13) { m_w = 1e-13; flags |= COPRO_ST_OVF; }   // the end of double precision
        break;
    }
    case CMD_MANDEL_DRAW: {
        const uint8_t t = a8(); const uint16_t it = a16();
        m_target = t > 3 ? 0 : t;
        m_iter = it < 1 ? 1 : it > 4096 ? 4096 : it;
        mandel_size(m_target, &m_cols, &m_rows);
        m_row = 0;                              // copro_task draws it a row at a time
        break;
    }
    case CMD_MANDEL_GET: res_real_d(m_cx); res_real_d(m_cy); res_real_d(m_w); break;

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
                if (end < 16384 && is_dirty(b, end)) { end++; continue; }
                unsigned g = 0;
                while (g < 9 && end + g < 16384 && !is_dirty(b, end + g)) g++;
                if (g < 9 && end + g < 16384) { end += g; continue; }
                break;
            }
            res8((uint8_t)i); res8((uint8_t)(i >> 8)); res8((uint8_t)(end - i)); res8((uint8_t)((end - i) >> 8));
            for (unsigned k = i; k < end; k++) dirty[b][k >> 5] &= ~(1u << (k & 31));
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
        for (int y = 0; y < PAGE_LINES; y++)
            for (int x = 0; x < imgw && x < 1024; x++)
                wput(x, y + PAGE_LINES * to, wget(x, y + PAGE_LINES * from));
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
    case CMD_DRAW_RESET:
        for (int i = 0; i < OBJ_MAX; i++) { obj[i].id = 255; obj[i].drawn[0] = obj[i].drawn[1] = false; obj[i].vx = obj[i].vy = 0; }
        for (int i = 0; i < 16; i++) spr_map[i] = (uint8_t)i;
        for (int i = 0; i < MODEL_MAX; i++) { uint8_t *m = model_mem(i); if (m) model_forget(m); }
        if (pg_double || scr_ax || scr_ay || scr_bx || scr_by) {
            scr_ax = scr_ay = scr_bx = scr_by = 0;
            v9990_lock(); apply_scroll(0); v9990_unlock();
        }
        pg_double = false; pg_draw = 0; flip_wait = false;
        vp_x = vp_y = vp_w = vp_h = 0;
        m_row = -1;
        break;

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
        texc_forget();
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

    // ---- the pseudo-3D road
    case CMD_TRACK_SET: {
        const unsigned first = a16(); const uint8_t n = a8();
        uint8_t *t = mem_ptr(ROAD_MEM);
        for (unsigned i = 0; i < n * 4u; i++) { const uint8_t b = a8(); if (t && first * 4u + i < ROAD_MAX * 4u) t[first * 4u + i] = b; }
        if (first == 0) road_len = 0;
        if ((int)(first + n) > road_len) road_len = first + n > ROAD_MAX ? ROAD_MAX : (int)(first + n);
        int y = 0;                              // the heights: each segment's hill added up (x 8)
        for (int i = 0; i < road_len && t; i++) { road_y[i] = (int16_t)y; y += (int8_t)t[4 * i + 1] * 8; if (y > 30000) y = 30000; if (y < -30000) y = -30000; }
        break;
    }
    case CMD_ROAD_STYLE: { const uint8_t k = a8() ? 1 : 0; for (int i = 0; i < 9; i++) road_style[k][i] = a8(); break; }
    case CMD_ROAD_CARS: {
        const uint8_t n = a8();
        rcar_n = 0;
        for (unsigned i = 0; i < n; i++) {
            const unsigned sg = a16(); const uint8_t fr = a8(); const int8_t x = (int8_t)a8(); const uint8_t md = a8(), sp = a8();
            if (rcar_n < ROAD_CARMAX) {
                rcar_t *c = &rcars[rcar_n++];
                c->seg = (uint16_t)(road_len ? sg % road_len : 0); c->frac = fr; c->x = x; c->model = md; c->speed = sp; c->rel = 0;
            }
        }
        break;
    }
    case CMD_ROAD_MOVE: {                      // the cars driven on; what the player hit, passed
        const uint8_t dt = a8(); const unsigned sg = a16(); const uint8_t fr = a8(); const int px = s16();
        int hit, passes;
        road_move_cars(dt, (int)sg, fr, px, &hit, &passes);
        res8((uint8_t)hit); res8((uint8_t)passes);
        break;
    }
    case CMD_ROAD_DRAW: {
        const uint8_t t = a8(); const unsigned sg = a16(); const uint8_t fr = a8(); const int px = s16();
        const uint8_t md = a8(); const int8_t steer = (int8_t)a8();
        road_draw(t > 3 ? 0 : t, (int)sg, fr, px, md, steer);
        break;
    }

    // ---- hardware scroll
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
            v9990_lock();
            for (int y = 0; y < 212; y++) for (int x = 0; x < 512; x++) wput(x, y, 0);
            v9990_unlock();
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

    // ---- the I2C and SPI ports (raw bytes, whatever the format)
    case CMD_I2C_SETUP: { const uint16_t k = a16(); hal_i2c_setup(k * 1000u); i2c_on = k != 0; break; }
    case CMD_I2C_XFER: {
        const uint8_t addr = a8() & 0x7F;
        const uint16_t nw = a16();
        const uint32_t nr = io_read_n(a16());
        const uint32_t w = io_take(nw);
        i2c_auto();
        const int st = hal_i2c_xfer(addr, io_wbuf, w, io_rbuf, nr);
        res8((uint8_t)st);
        for (uint32_t i = 0; i < nr; i++) res8(st ? 0xFF : io_rbuf[i]);
        break;
    }
    case CMD_SPI_SETUP: {
        const uint16_t k = a16(); const uint8_t mode = a8();
        hal_spi_setup(k * 1000u, mode & 3); spi_on = k != 0;
        break;
    }
    case CMD_SPI_CS: { const uint8_t cs = a8(); const uint8_t level = a8(); spi_auto(); hal_spi_cs(cs & 1, level != 0); break; }
    case CMD_SPI_WRITE: { const uint32_t n = io_take(a16()); spi_auto(); hal_spi_xfer(io_wbuf, 0, 0, n); break; }
    case CMD_SPI_READ: {
        const uint32_t n = io_read_n(a16()); const uint8_t fill = a8();
        spi_auto();
        hal_spi_xfer(0, fill, io_rbuf, n);
        for (uint32_t i = 0; i < n; i++) res8(io_rbuf[i]);
        break;
    }
    case CMD_SPI_XFER: {
        uint32_t n = io_take(a16());
        if (n > COPRO_IO_READ_MAX) { flags |= COPRO_ST_OVF; n = COPRO_IO_READ_MAX; }
        spi_auto();
        hal_spi_xfer(io_wbuf, 0, io_rbuf, n);
        for (uint32_t i = 0; i < n; i++) res8(io_rbuf[i]);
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
#endif
static void UB_HOT(execute)(uint8_t op, uint32_t len) {
    flags = 0;
    copro_work.cmds++;
#if !(defined(UB_DEVICE) && UB_DEVICE)
    copro_op_count[op]++;
#endif
    resolve_viewport();
    if (is_quick[op]) (void)exec_quick(op); else execute_rest(op, len);
}

// The bench (the USB console, core 0; the CPC not sending): command cmd[0] with operands
// cmd[1..len-1], run n times from the command queue as execute() runs it. Results dropped.
// -> the time in 1/4 us (hal_now_cycles), the work in copro_work (zeroed first)
long long UB_HOT(copro_bench)(const uint8_t *cmd, uint32_t len, uint32_t n) {
    while (cmdq_r != cmdq_w || m_row >= 0 || flip_wait) copro_task();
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
void copro_bench_canvas(uint8_t rom) { canvas = rom_canvas(rom); canvas_r1 = 40; canvas_new = true; }

void UB_HOT(copro_task)(void) {
    if (flip_wait) {                            // GFX_FLIP: nothing more until the picture has it
        // shown (the display has started a picture since) and paced by the chip's own
        // fields: 50 or 60 a second whatever rate the card's DVI output runs at
        // (with the CPC's screen on HDMI the V9990's picture is not drawn: its field alone)
        if ((v9990_display_frame() == flip_frame && !cpcvid_screen) || v9990_field() == flip_field) { executing = 1; return; }
        flip_wait = false;
        executing = 0;
    }
    if (m_row >= 0) {                           // a Mandelbrot picture being drawn
        executing = 1;
        if (tm_busy()) return;                  // (the timing model: the last row not done yet)
        resolve_viewport();
        mandel_row();
        tm_charge_us(TM_MANDEL_ROW_US);
        v9990_touch();
        if (m_row < 0) executing = 0;
        return;
    }
    while (cmdq_r != cmdq_w && m_row < 0 && !flip_wait) {
        executing = 1;
        const uint32_t at = cmdq_r;
        if (!tm_due(at)) break;                 // (the timing model: the card has not got to it yet)
        const uint8_t op = cmdq[at & (CMDQ_SIZE - 1)];
        const uint32_t len = (uint32_t)(cmdq[(at + 1) & (CMDQ_SIZE - 1)] | cmdq[(at + 2) & (CMDQ_SIZE - 1)] << 8);
        arg_at = at + 3;
        const uint32_t drew = copro_work.dots + copro_work.mem;   // (VRAM written: the picture changed)
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
        const copro_work_t before = copro_work;
        uint8_t first[4];
        for (int i = 0; i < 4; i++) first[i] = cmdq[(at + 3 + i) & (CMDQ_SIZE - 1)];
        execute(op, len);
        tm_charge(op, first, &before);
#else
        execute(op, len);
#endif
        if (copro_work.dots + copro_work.mem != drew) v9990_touch();
        cmdq_r = at + 3 + len;                  // the bytes are free only now
        executing = flip_wait;                  // a flip stays BUSY until it is on screen
    }
}

// The CPC's reset: nothing drawn or waited for carries over (copro_reset, from core 1, before
// core 0 runs a command again)
static void late_reset(void) {
    pg_double = false; pg_draw = 0; pg_cur = -1; flip_wait = false;
    scr_ax = scr_ay = scr_bx = scr_by = 0;
    con_on = false;
    road_len = 0; rcar_n = 0;
    clip_ymax = 1 << 30; canvas_quiet = false;
    for (int n = 0; n < HSPR_MAX; n++) { hs_on[n] = false; hs_vx[n] = hs_vy[n] = 0; }
    if (spi_on) { hal_spi_cs(0, true); hal_spi_cs(1, true); }   // no device left selected
}
