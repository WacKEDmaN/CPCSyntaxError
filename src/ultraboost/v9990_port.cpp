// v9990_port.cpp - the shared V9990 core behind the card's bus (see v9990.h)
#include "v9990_port.h"
#include "splash.h"
#include "copro.h"

#include "bus.h"
#include "devices.h"
#include "hal.h"

using UB_V9990_NS::V9990;

static V9990 *chip;
static volatile bool dirty;             // core 0 moved the chip on: restage
// Anything that can change the picture bumps this (both cores; a lost bump between them still
// leaves it different). The DVI drawer stops while it stays the same (v9990_picture_still).
static volatile uint32_t changes;
void v9990_touch(void) { changes++; }
uint32_t v9990_changes(void) { return changes; }

#define PORT_BASE 0xFF60
#if defined(UB_DEVICE) && UB_DEVICE
#define SLICE_CYCLES (4 * 4)            // core 0 steps the chip 4 us at a time
#endif

#if defined(UB_DEVICE) && UB_DEVICE
#define UB_PRAM __attribute__((section(".time_critical.v9990port")))   // in SRAM (every command asks these)
#else
#define UB_PRAM
#endif

// (a layout experiment, off unless UB_LAYOUT_PAD is set: padding here, in front of the
// coprocessor's code in SRAM and in flash, to see how much code's place alone moves the bench)
#if defined(UB_LAYOUT_PAD) && defined(UB_DEVICE) && UB_DEVICE
UB_PRAM __attribute__((noinline)) void ub_pad_ram(void) { __asm volatile(".rept 26 ; nop ; .endr"); }
__attribute__((noinline)) void ub_pad_flash(void) { __asm volatile(".rept 512 ; nop ; .endr"); }
void v9990_attach(V9990 *c) { chip = c; if (!c) { ub_pad_ram(); ub_pad_flash(); } }
#else
void v9990_attach(V9990 *c) { chip = c; }
#endif
V9990 *v9990_chip() { return chip; }

void v9990_lock(void) { hal_v9990_lock(); }
void v9990_unlock(void) { hal_v9990_unlock(); }

// The chip's time for a port access. On the card the chip runs on core 0's clock, so an
// access is applied where the chip is now (no catching up on the bus core). The emulator
// moves its GFX9000 itself; there the access goes at the CPC's time.
static long long access_time(void) {
#if defined(UB_DEVICE) && UB_DEVICE
    return (long long)(chip->nowUs * 4.0);
#else
    return hal_now_cycles();
#endif
}

static void UB_FAST(stage_all)(void) {
    for (int p = 0; p < 16; p++)
        bus_set_read((uint8_t)(PORT_V9990_BASE | p), (uint8_t)chip->peekPort(PORT_BASE | p));
    hal_set_int(chip->intAsserted());
}

static void make_chip(void) {
#if defined(UB_DEVICE) && UB_DEVICE
    if (!chip) {                        // VRAM: V9990Vram::storage, set by main (PSRAM)
        chip = new V9990();
        chip->setEnabled(true);
    }
#endif
}

void v9990_reset(void) {
    changes++;
    make_chip();
    if (!chip) return;
    hal_v9990_lock();
    chip->reset();
    stage_all();
    hal_v9990_unlock();
}

void UB_FAST(v9990_write)(uint8_t p, uint8_t data) {
    changes++;                          // (a register, VRAM, the palette, a command: any of them)
    splash_on = false;                  // (the CPC uses the V9990: the start-up screen is done)
    if (!chip) return;
    hal_v9990_lock();
    chip->writePort(PORT_BASE | p, data, access_time());
    stage_all();
    hal_v9990_unlock();
}

void UB_FAST(v9990_after_read)(uint8_t p) {
    if (!chip) return;
    hal_v9990_lock();
    chip->readPort(PORT_BASE | p, access_time());   // the side effect; the byte was staged
    stage_all();
    hal_v9990_unlock();
}

void UB_FAST(v9990_poll)(void) {
    if (!chip) return;
#if defined(UB_DEVICE) && UB_DEVICE
    if (!dirty) return;                 // nothing moved since the last staging
    dirty = false;
#endif
    hal_v9990_lock();
    stage_all();
    hal_v9990_unlock();
}

void v9990_task(void) {
#if defined(UB_DEVICE) && UB_DEVICE
    if (!chip) return;
    const long long now = hal_now_cycles();
    // under 16 us behind, and no command running: later (the raster needs no finer steps, and a
    // step costs about 3 us of core 0, which a coprocessor command would otherwise wait for)
    static long long last;
    if (now - last < 64 && !(chip->commandStatus & 1)) return;
    last = now;
    hal_v9990_lock();
    long long at = (long long)(chip->nowUs * 4.0);
    // Behind (a long command): catch up a slice at a time, so core 1 never waits long.
    long long target = at + SLICE_CYCLES < now ? at + SLICE_CYCLES : now;
    if (chip->commandStatus & 1) changes++;      // a command (LMMV ...) running: VRAM changing
    chip->advanceTo(target);
    if (chip->pictureMoved) { chip->pictureMoved = false; changes++; }   // (a still picture drawn while it was moved: draw it again)
    hal_v9990_unlock();
    dirty = true;
#endif
}

UB_PRAM int v9990_image_width(void) { return chip ? chip->imageWidth() : 0; }
UB_PRAM int v9990_image_height(void) { return chip ? chip->imageHeight() : 0; }
int v9990_bits_per_dot(void) { return chip ? chip->bitsPerDot() : 8; }
void v9990_put_dot(int x, int y, unsigned colour) { changes++; if (chip) chip->putDotPlain(x, y, (int)colour); }
#if UB_V9990_EXTERNAL_VRAM
// the first 64K of each VRAM half, in SRAM (V9990Vram): both B1 pages drawn and shown from here
static uint8_t vram_sram[2 * UB_V9990_NS::V9990Vram::FAST_HALF] __attribute__((aligned(4)));
#endif
void v9990_set_vram_storage(uint8_t *storage) {
#if UB_V9990_EXTERNAL_VRAM
    UB_V9990_NS::V9990Vram::storage = storage;
    UB_V9990_NS::V9990Vram::fast = vram_sram;
#else
    (void)storage;
#endif
}

static volatile uint32_t render_frames;

void v9990_queue_scroll(const int regs[8]) { changes++; if (chip) chip->queueScroll(regs); }
void v9990_set_reg(int r, int v) { changes++; if (chip) chip->setReg(r, v); }
int v9990_get_reg(int r) { return chip ? chip->reg(r) : 0; }
void v9990_vram_write(uint32_t a, uint8_t v) { changes++; if (chip) chip->vram[a & 0x7FFFF] = v; }
uint8_t v9990_vram_read(uint32_t a) { return chip ? chip->vram[a & 0x7FFFF] : 0; }
void v9990_set_palette(int n, int r, int g, int b) {
    changes++;
    if (!chip) return;
    n &= 63;
    chip->palette[n * 4] = (uint8_t)(r & 31); chip->palette[n * 4 + 1] = (uint8_t)(g & 31); chip->palette[n * 4 + 2] = (uint8_t)(b & 31);
}

uint32_t v9990_display_frame(void) {
#if defined(UB_DEVICE) && UB_DEVICE
    return render_frames;
#elif defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
    if (copro_tm_active()) return copro_tm_display_frame();   // the card's pace (copro.c)
    return chip ? chip->fieldsDone : 0;
#else
    return chip ? chip->fieldsDone : 0;
#endif
}

uint32_t v9990_field(void) { return chip ? chip->fieldsDone : 0; }
// true when the picture cannot have changed since `since` (v9990_changes): the DVI drawer may
// stop. Not in an interlaced mode, whose two fields differ.
bool v9990_picture_still(uint32_t since) {
    static bool was_splash = true;      // (the start-up screen moves, and when it ends the V9990's picture is drawn)
    if (splash_on) { was_splash = true; return changes == since && splash_still(); }
    if (was_splash) { was_splash = false; return false; }
    return changes == since && !(chip && (chip->reg(7) & 0x02));
}

#define LINE_DOTS 1152                  // (the most a mode shows: B7's 1024 and its borders)
static uint32_t *const line = UB_V9990_NS::v9990LineWork;   // LINE_DOTS of them (renderLine's colours; the core's own row work too)
void v9990_new_picture(void) {          // a new picture: the scroll it shows, taken now
    if (!chip) return;
    hal_v9990_lock();
    chip->externalScrollLatch = true;
    chip->applyQueuedScroll();
    chip->scrollAYHigh = chip->reg(18);
    chip->scrollBYHigh = chip->reg(22);
    hal_v9990_unlock();
    render_frames++;
}
void v9990_render_row(uint8_t *dst, int width, int row, int rows) {
    if (splash_on) {                    // the start-up screen (splash.c): the row made apart, then put
        uint8_t *const b = (uint8_t *)line;   // in the frame buffer whole (painted there, the scan-out
        splash_row(b, width, row, rows);      // caught rows with the background but no logo yet: flicker)
        if (dst != b) for (int x = 0; x < width; x++) dst[x] = b[x];
        return;
    }
    if (row == 0) v9990_new_picture();
    if (!chip || !chip->displaying() || chip->rasterStale()) { for (int x = 0; x < width; x++) dst[x] = 0; return; }
    const int lines = chip->raster.visibleLines(), dots = chip->raster.visibleDots();
    if (dots <= 0 || dots > LINE_DOTS || lines <= 0) return;
    const int vline = lines > rows ? row + (lines - rows) / 2 : row * lines / rows;
    if (chip->renderLine332(vline, dst, width)) return;      // the bit-map modes: the fast way
    // NTSC is 240 lines (14 + 212 + 14) to the output's 240 rows; PAL's 290 (41 + 212 + 37)
    // are cut to the middle 240 rather than squashed
    chip->renderLine(vline, line);
    for (int x = 0; x < width; x++) {
        const uint32_t c = line[x * dots / width];
        const uint32_t r = c & 0xff, g = c >> 8 & 0xff, b = c >> 16 & 0xff;
        dst[x] = (uint8_t)((r & 0xe0) | (g & 0xe0) >> 3 | (b & 0xc0) >> 6);   // RGB332 as dvi.c sets it: red at the top
    }
}

bool v9990_narrow(void) {               // (RGB332 shows BD8's and the palettes' dots as well: only
    if (!chip || splash_on) return false;   //  the modes with more colours than that take 16 bits)
    const int dots = chip->raster.visibleDots(), bpp = chip->bitsPerDot(), plan = chip->reg(13) >> 6;
    return dots > 0 && dots <= 320 && (bpp == 16 || (bpp == 8 && plan >= 2));
}
static int depth_now(void);
int v9990_depth(void) {
    static int was;
    if (!chip || splash_on || !chip->displaying()) return was = 0;
    if (chip->rasterStale()) return was;        // (the new mode's from the next field on)
    return was = depth_now();
}
static int depth_now(void) {
    const int dots = chip->raster.visibleDots(), bpp = chip->bitsPerDot(), plan = chip->reg(13) >> 6;
    if (dots <= 0 || dots > LINE_DOTS) return 0;
    if (chip->reg(6) >> 6 < 2 || bpp < 8 || (bpp == 8 && plan == 0)) return 2;
    if (bpp == 8 && plan == 1) return 0;
    return dots <= 320 ? 1 : 3;
}
uint32_t v9990_depth_key(void) {
    return chip ? (uint32_t)chip->reg(6) | (uint32_t)chip->reg(7) << 8 | (uint32_t)chip->reg(13) << 16 | (uint32_t)chip->reg(8) << 24 : 0;
}
void v9990_palette15(uint16_t *lut) {
    for (int i = 0; i < 64; i++) {
        const uint8_t *p = chip ? chip->palette.data() + 4 * i : nullptr;
        const unsigned r = p ? p[0] & 31 : 0, g = p ? p[1] & 31 : 0, b = p ? p[2] & 31 : 0;
        lut[i] = (uint16_t)(g << 10 | r << 5 | b);
    }
}
void v9990_render_index(uint8_t *dst, int width, int row, int rows) {
    if (row == 0) v9990_new_picture();
    const int lines = chip ? chip->raster.visibleLines() : 0, dots = chip ? chip->raster.visibleDots() : 0;
    if (splash_on || !chip || !chip->displaying() || chip->rasterStale() || dots <= 0 || dots > LINE_DOTS || lines <= 0) {
        for (int x = 0; x < width; x++) dst[x] = 64;
        return;
    }
    const int vline = lines > rows ? row + (lines - rows) / 2 : row * lines / rows;
    if (chip->renderLine332(vline, dst, width, true)) return;
    // the pattern modes, cursors: the whole colours, each then found in the palette (by a hash of it:
    // 64 colours in 128 places; a colour that comes again at once, straight)
    static uint16_t pal[64];
    static uint8_t at[128];                     // an entry + 1, 0 none
    #define HASH(c) (((c) ^ (c) >> 6 ^ (c) >> 11) & 127u)
    if (row == 0) {
        v9990_palette15(pal);
        for (int i = 0; i < 128; i++) at[i] = 0;
        for (int i = 0; i < 64; i++) {
            unsigned h = HASH(pal[i]);
            while (at[h] && pal[at[h] - 1] != pal[i]) h = (h + 1) & 127;
            if (!at[h]) at[h] = (uint8_t)(i + 1);
        }
    }
    chip->renderLine(vline, line);
    uint32_t last = 0xFFFFFFFFu;
    uint8_t v = 64;
    for (int x = 0; x < width; x++) {
        const uint32_t c = line[x * dots / width] & 0xFFFFFFu;
        if (c != last) {
            const unsigned d = (c >> 8 & 0xF8) << 7 | (c & 0xF8) << 2 | c >> 19;
            unsigned h = HASH(d);
            while (at[h] && pal[at[h] - 1] != d) h = (h + 1) & 127;
            v = at[h] ? (uint8_t)(at[h] - 1) : 64;
            last = c;
        }
        dst[x] = v;
    }
}
void v9990_render_row16(uint16_t *dst, int width, int row, int rows) {
    uint8_t *const b8 = (uint8_t *)line;        // (1024 of the shared line's bytes)
    if (splash_on || !chip || !chip->displaying() || chip->rasterStale()) {    // the start-up screen, black: from the 8-bit row
        if (width > 1024) width = 1024;
        v9990_render_row(b8, width, row, rows);
        for (int x = 0; x < width; x++) {
            const unsigned c = b8[x], r = c >> 5, g = c >> 2 & 7, b = c & 3;
            dst[x] = (uint16_t)((g * 31 / 7) << 10 | (r * 31 / 7) << 5 | b * 31 / 3);
        }
        return;
    }
    if (row == 0) v9990_new_picture();
    v9990_live_row(dst, width, row, rows);
}
static int vline_of(int row, int rows) {
    const int lines = chip->raster.visibleLines();
    return lines > rows ? row + (lines - rows) / 2 : row * lines / rows;
}
// where row's image row is in VRAM, when that is the slow (PSRAM) part: dvi.c fetches it ahead by DMA
bool v9990_live_source(int row, int rows, const uint8_t **even, const uint8_t **odd, int *bytes, int *base) {
    if (!chip || !chip->displaying() || chip->rasterStale()) return false;
    int n = 0;
    const int b = chip->rowBase(vline_of(row, rows), &n);
    if (b < 0 || n > 1024) return false;
    *even = &chip->vram[(size_t)(b >> 1)]; *odd = &chip->vram[(size_t)(0x40000 + (b >> 1))];
    *bytes = n / 2; *base = b;
    uint8_t *fast, *slow;
    v9990_vram_regions(&fast, &slow);
    return !(fast && *even >= fast && *even < fast + 0x20000);
}
void v9990_live_row(uint16_t *dst, int width, int row, int rows) { v9990_live_row_from(dst, width, row, rows, nullptr, nullptr, -1); }
void v9990_live_row_from(uint16_t *dst, int width, int row, int rows, const uint8_t *s0, const uint8_t *s1, int sbase) {
    if (!chip || !chip->displaying() || chip->rasterStale()) { for (int x = 0; x < width; x++) dst[x] = 0; return; }
    const int lines = chip->raster.visibleLines(), dots = chip->raster.visibleDots();
    if (dots <= 0 || dots > LINE_DOTS || lines <= 0) return;
    const int vline = lines > rows ? row + (lines - rows) / 2 : row * lines / rows;
    if (chip->renderLine15(vline, dst, width, s0, s1, sbase)) return;
    chip->renderLine(vline, line);      // YJK, the pattern modes, cursors: the whole colour, then 5 bits each
    for (int x = 0; x < width; x++) {
        const uint32_t c = line[x * dots / width];
        const uint32_t r = c & 0xff, g = c >> 8 & 0xff, b = c >> 16 & 0xff;
        dst[x] = (uint16_t)((g & 0xf8) << 7 | (r & 0xf8) << 2 | b >> 3);
    }
}
uint8_t *v9990_vram_at(uint32_t phys) { return chip ? &chip->vram[phys & 0x7FFFF] : nullptr; }
UB_PRAM void v9990_vram_regions(uint8_t **fast, uint8_t **slow) {
#if UB_V9990_EXTERNAL_VRAM
    *fast = chip ? chip->vram.f : nullptr;
    *slow = chip ? chip->vram.p : nullptr;
#else
    *fast = nullptr;
    *slow = chip ? chip->vram.data() : nullptr;
#endif
}
UB_PRAM uint8_t *v9990_bitmap(int *bpp, int *width, int *height) {
    if (!chip || !chip->bitmapLayout(bpp, width, height)) return nullptr;
    uint8_t *fast, *slow;
    v9990_vram_regions(&fast, &slow);
    return slow;
}
unsigned v9990_get_dot(int x, int y) { return chip ? (unsigned)chip->getDot(x, y) : 0; }
