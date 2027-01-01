// v9990_port.cpp - the shared V9990 core behind the card's bus (see v9990.h)
#include "v9990_port.h"
#include "splash.h"
#include "copro.h"
#include "dvi.h"
#include "cpcvid.h"

#include "bus.h"
#include "devices.h"
#include "hal.h"

using UB_V9990_NS::V9990;

static V9990 *chip;
// Anything that can change the picture bumps this (both cores; a lost bump between them still
// leaves it different). The DVI drawer stops while it stays the same (v9990_picture_still).
static volatile uint32_t changes;
void v9990_touch(void) { changes++; }
uint32_t v9990_changes(void) { return changes; }

#define PORT_BASE 0xFF60
#if defined(UB_DEVICE) && UB_DEVICE
#define SLICE_CYCLES (64 * 4)           // core 0 moves the raster on 64 us at a time (a line)
#define WORK_SMALL 96                   // VRAM words: a command this small (a letter) is done with the write that starts it
#define WORK_SLICE 128                  // and of a bigger one core 0 does this much between two chances for core 1
#define AWAY_US 20                      // core 0 not back for so long: core 1 draws
#define CORE1_SLICE 32                  // and so much at a time (words)
#define WORK_US 300                     // and leaves it for its other work after this long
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
#if defined(UB_DEVICE) && UB_DEVICE
void v9990_attach(V9990 *c) { chip = c; }
#else
static double pace_us(const V9990 &c, double &row);
void v9990_attach(V9990 *c) {           // (the emulator: the card's code and the card's time)
    chip = c;
    if (c) { c->quick = true; c->pace = pace_us; }
}
#endif
#endif
V9990 *v9990_chip() { return chip; }

void v9990_lock(void) { hal_v9990_lock(); }
void v9990_unlock(void) { hal_v9990_unlock(); }

// The chip's time for a port access. On the card the raster runs on core 0's clock and the commands as fast as they
// can, so an access has none (V9990::portWrite). The emulator moves its GFX9000 itself; there the access goes at the CPC's time.
#if !(defined(UB_DEVICE) && UB_DEVICE)
static long long access_time(void) { return hal_now_cycles(); }
#include "v9990_timing.h"
#define WORK_SMALL 96                   // (as the card's, above)
static long long staged_at;             // core 1 is at the last access until then: the bytes to read are the ones before it
#if defined(UB_TIMING_MODEL) && UB_TIMING_MODEL
static double pace_us(const V9990 &c, double &row) {    // 16 bits of the running command's work now, us, and a row of it
    if (!copro_tm_active()) return 0;
    const int op = c.engine.op & 15, lop = c.reg(45);
    const bool deep = (c.reg(6) & 3) == 3;
    const double load = copro_tm_core0_busy() ? CARD_LOAD_AWAY : cpcvid_screen ? CARD_LOAD_CPC : v9990_depth() < 3 ? CARD_LOAD_FRAME
                      : c.overlayMask ? CARD_LOAD_WINDOWS : CARD_LOAD_DESKTOP;
    static const float output[DVI_OUTPUTS] = { 1, 0.97f, 1.10f, 1.14f, 1.14f, 1.21f, 1.04f, 1.21f };   // ("vbench" at each, 2027-01-01)
    double us = card_unit_us[op];
    row = 4 * us;
    if ((op == 2 || op == 4) && deep) { us = card_unit_deep_us[op == 4]; row = 4 * us; }
    else if (op == 2) { us = CARD_FILL_WORD_US; row = CARD_FILL_ROW_US; }
    else if (op == 4 && (c.reg(6) < 0x80 || ((c.engine.sx0 ^ c.engine.x0) & (15 >> ((c.reg(6) & 3) + 1))))) { us = CARD_COPY_TURNED_US; row = 4 * us; }
    if ((op == 2 || op == 4) && (lop & 0x10 || (lop & 15) != 12)) { const double more = op == 4 ? CARD_COPY_TP : CARD_FILL_XOR; us *= more; row *= more; }
    const double all = load * output[cpcvid_output < DVI_OUTPUTS ? cpcvid_output : 0];
    row *= all;
    return us * all;
}
// Core 1's time for an access, from when it gets to it
static void takes(double us) {
    const long long now = hal_now_cycles();
    if (copro_tm_active()) staged_at = (staged_at > now ? staged_at : now) + (long long)(us * 4.0 + 0.5);
}
#else
static double pace_us(const V9990 &, double &) { return 0; }
static void takes(double) {}
#endif
#endif

#if defined(UB_DEVICE) && UB_DEVICE
// What core 0 is at, without the lock (an interrupt of its may come in the middle, 30 us long, and core 1 has the CPC waiting):
// b0 a command, b1 the raster. Core 1 waits only for an access that would touch the same
static volatile uint8_t core0_at;
static void UB_FAST(lock_when)(int free) {      // core 1: the lock, with core 0 at none of `free`
    for (;;) {
        hal_v9990_lock();
        if (!(core0_at & free)) return;
        hal_v9990_unlock();
        __asm volatile("nop; nop; nop; nop; nop; nop; nop; nop");
    }
}
static inline int needs(int p) { return p == 2 ? 1 : p == 7 ? 3 : p == 3 && (unsigned)((chip->regSelect & 63) - 32) <= 20u; }
#else
static void lock_when(int) { hal_v9990_lock(); }
#endif
static bool int_low;                    // /INT, as it is now
static void stage_all(void) {
#if !(defined(UB_DEVICE) && UB_DEVICE)
    if (hal_now_cycles() < staged_at) return;       // (v9990_poll, later)
#endif
#if defined(UB_DEVICE) && UB_DEVICE
    chip->statusRest = chip->readStatus() & ~0x91;
#endif
    for (int p = 0; p < 16; p++)
        bus_set_read((uint8_t)(PORT_V9990_BASE | p), (uint8_t)chip->peekPort(PORT_BASE | p));
    hal_set_int(int_low = chip->intAsserted());
}
#if defined(UB_DEVICE) && UB_DEVICE
// Only what an access or a command changed (V9990::portWrite's bits): the CPC may do one every 4 us
#define STAGE_ENGINE (1 << 2 | 1 << 3 | 1 << 5 | 1 << 6 | 1 << 16)
static void UB_FAST(stage)(int changed) {
    if (changed & ~STAGE_ENGINE) {
        if (changed > 0xffff) { stage_all(); return; }
        for (int p = 0; p < 16; p++) if (changed >> p & 1) bus_set_read((uint8_t)(PORT_V9990_BASE | p), (uint8_t)chip->peekPort(PORT_BASE | p));
        return;
    }
    if (changed & 1 << 3) bus_set_read(PORT_V9990_BASE | 3, (uint8_t)chip->readRegister(chip->regSelect));
    if (!(changed & 1 << 5)) return;
    if (chip->systemReset) return;      // (as P#7 left them)
    bus_set_read(PORT_V9990_BASE | 2, (uint8_t)chip->outNow());
    bus_set_read(PORT_V9990_BASE | 6, (uint8_t)(chip->pendingIrq & 7));
    const bool now = chip->intAsserted();
    if (now != int_low) hal_set_int(int_low = now);
    bus_set_read(PORT_V9990_BASE | 5, (uint8_t)chip->statusNow());
}
#endif

static void make_chip(void) {
#if defined(UB_DEVICE) && UB_DEVICE
    if (!chip) {                        // VRAM: V9990Vram::storage, set by main (PSRAM)
#if defined(UB_DEVICE) && UB_DEVICE
        static_assert(sizeof(V9990) <= 1024, "bigger: raise the heap ld/section_extra_post_data.incl asks for by as much");
#endif
        chip = new V9990();
        chip->setEnabled(true);
        chip->quick = true;
    }
#endif
}

void v9990_reset(void) {
    changes++;
    make_chip();
    if (!chip) return;
    lock_when(3);
#if !(defined(UB_DEVICE) && UB_DEVICE)
    staged_at = 0;
#endif
    chip->reset();
    stage_all();
    hal_v9990_unlock();
}

void UB_FAST(v9990_write)(uint8_t p, uint8_t data) {
    changes++;                          // (a register, VRAM, the palette, a command: any of them)
    splash_on = false;                  // (the CPC uses the V9990: the start-up screen is done)
    if (!chip) return;
#if defined(UB_DEVICE) && UB_DEVICE
    lock_when(needs(p));
    int changed = chip->portWrite(p, data);
    if (changed & 1 << 5 && p == V9990_P_REGDATA && (chip->commandStatus & 1) && chip->small()) chip->engineWork(WORK_SMALL);
    stage(changed);
#else
    hal_v9990_lock();
    chip->advanceTo(access_time());
    const bool was = chip->engineBusy();
    const int changed = chip->portWrite(p, data);
    double us = p == 2 ? CARD_US_DATA_OUT : p == 0 ? CARD_US_VRAM : CARD_US_ACCESS;
    if (changed & 1 << 5 && p == V9990_P_REGDATA && chip->engineBusy()) {   // a command started
        if (was) us += CARD_US_SLICE;
        if (chip->small()) { double row = 0; us += WORK_SMALL / 2 * pace_us(*chip, row); chip->engineWork(WORK_SMALL); }
        chip->engine.nextUs = chip->nowUs + us + (copro_tm_core0_busy() ? CARD_US_AWAY : CARD_US_START);
    }
    takes(us);
    stage_all();
#endif
    hal_v9990_unlock();
}

void UB_FAST(v9990_after_read)(uint8_t p) {
    if (!chip) return;
#if defined(UB_DEVICE) && UB_DEVICE
    if (p >= 4) return;                 // (they change nothing)
    if (p == 2 && !chip->systemReset) { const int b = chip->outNext(); if (b >= 0) bus_set_read(PORT_V9990_BASE | 2, (uint8_t)b); }  // (first of all; core 0 has no part in LMCM)
    lock_when(needs(p));
    if (const int changed = chip->portRead(p)) stage(changed);      // the side effect; the byte was staged
#else
    hal_v9990_lock();
    chip->advanceTo(access_time());
    if (p < 4) { chip->portRead(p); takes(p == 2 ? CARD_US_DATA_IN : CARD_US_ACCESS); }
    stage_all();
#endif
    hal_v9990_unlock();
}

void UB_FAST(v9990_poll)(void) {
#if !(defined(UB_DEVICE) && UB_DEVICE)      // (on the card core 0 stages what it changes)
    if (!chip) return;
    hal_v9990_lock();
    stage_all();
    hal_v9990_unlock();
#endif
}

#if defined(UB_DEVICE) && UB_DEVICE
// Core 1, from its loop: core 0 at something long (a coprocessor's command, a film, a line of the picture) and
// the CPC's drawing would wait for it. A few us of it at a time, the bus's interrupts off meanwhile
static volatile uint32_t task_seen;
uint32_t v9990_core1_slices;
void UB_FAST(v9990_core1)(void) {
    if (!chip || !(chip->commandStatus & 1) || bus_now() - task_seen < AWAY_US * (BUS_TICK_HZ / 1000000u)) return;
    const uint32_t s = hal_v9990_lock_short();
    if (!(core0_at & 1) && chip->engineBusy()) {
        v9990_core1_slices++;
        if (!chip->engineWork(CORE1_SLICE)) stage(STAGE_ENGINE);
    }
    hal_v9990_unlock_short(s);
}
#endif

void UB_FAST(v9990_task)(void) {
#if defined(UB_DEVICE) && UB_DEVICE
    if (!chip) return;
    struct Seen { ~Seen() { task_seen = bus_now(); } } seen;
    // The commands first: as fast as the card can
    if (chip->engineBusy()) {
        const long long t0 = hal_now_cycles();
        for (bool more = true; more && hal_now_cycles() - t0 < WORK_US * 4;) {
            uint32_t s = hal_v9990_lock_short();
            const bool busy = chip->engineBusy();       // (else the CPU's bytes: core 1 does those)
            if (busy) core0_at = 1;
            hal_v9990_unlock_short(s);
            if (!busy) break;
            more = chip->engineWork(WORK_SLICE);
            s = hal_v9990_lock_short();
            core0_at = 0;
            if (!more) stage(STAGE_ENGINE);
            hal_v9990_unlock_short(s);
        }
        changes++;                      // (VRAM changed)
    }
    // The raster: under 16 us behind, later (it needs no finer steps, and a step costs core 0 a few us,
    // which a coprocessor command would otherwise wait for). Behind (a long command): all of it, a line at a time
    const long long now = hal_now_cycles();
    static long long last;
    if (now - last < 64) return;
    last = now;
    uint32_t s = hal_v9990_lock_short();
    core0_at = 2;
    hal_v9990_unlock_short(s);
    for (int n = 0; n < 400; n++) {
        const long long at = (long long)(chip->nowUs * 4.0), target = now - at > 1000000 ? now : at + SLICE_CYCLES < now ? at + SLICE_CYCLES : now;
        chip->advanceTo(target);
        if (chip->pictureMoved) { chip->pictureMoved = false; changes++; }   // (a still picture drawn while it was moved: draw it again)
        if (target == now) break;
    }
    const int rest = chip->readStatus() & ~0x91;
    s = hal_v9990_lock_short();
    core0_at = 0;
    chip->statusRest = rest;
    stage(STAGE_ENGINE);
    hal_v9990_unlock_short(s);
#endif
}

UB_PRAM int v9990_image_width(void) { return chip ? chip->imageWidth() : 0; }
UB_PRAM int v9990_image_height(void) { return chip ? chip->imageHeight() : 0; }
#if !(defined(UB_DEVICE) && UB_DEVICE)
int v9990_across(void) {
    static const short w[] = { 256, 512, 192, 256, 384, 512, 768, 640, 640, 1024 };    // (V9990Mode: P1 P2 B0-B7)
    if (!chip) return 256;
    const int m = (int)chip->mode();
    return m < 10 ? w[m] : 512;
}
bool v9990_overlays_on(void) { return chip && chip->overlayMask; }
#endif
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

bool v9990_overlay_unseen(int slot, uint32_t row, uint32_t rows) {
    if (!chip || slot < 0 || slot >= V9990_OVERLAYS || chip->overlayNow[slot] < 0 || !chip->displaying()) return true;
    const auto &o = chip->overlays[chip->overlayNow[slot]];
    if (o.image) return row < 8 || row > rows - 24;         // (it scrolls: only between two pictures)
    const int lines = chip->raster.visibleLines(), r = (int)row, n = (int)rows;
    if (lines <= 0) return true;
    const int ry = chip->overlayLine(lines > n ? r + (lines - n) / 2 : r * lines / n) - o.y;
    return ry < -8 || ry > o.h;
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
void UB_FAST(v9990_new_picture)(void) {          // a new picture: the scroll it shows, taken now
    if (!chip) return;
#if defined(UB_DEVICE) && UB_DEVICE
    const uint32_t s = hal_v9990_lock_short();
#else
    hal_v9990_lock();
#endif
    chip->externalScrollLatch = true;
    chip->applyQueuedScroll();
    chip->scrollAYHigh = chip->reg(18);
    chip->scrollBYHigh = chip->reg(22);
#if defined(UB_DEVICE) && UB_DEVICE
    hal_v9990_unlock_short(s);
#else
    hal_v9990_unlock();
#endif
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
    if (v9990_live_all) return was = 3;          // (display off or on: there is no other kind)
    if (!chip || splash_on || !chip->displaying()) return was = 0;
    if (chip->rasterStale()) return was;        // (the new mode's from the next field on)
    return was = depth_now();
}
volatile uint8_t v9990_overlay_lost;
void v9990_overlay(int slot, int key, int x, int y, int w, int h, bool twice, int bits, const uint8_t *lo, const uint8_t *hi, int stride, bool image, bool front) {
    static uint8_t last;                        // (the one given up last may still be in use for a row)
    if (!chip || slot < 0 || slot >= V9990_OVERLAYS) return;
    const int was = chip->overlayNow[slot];
    if (key < 0) { chip->overlayAlone = (uint8_t)(chip->overlayAlone & ~(1u << slot)); chip->overlayMask = (uint8_t)(chip->overlayMask & ~(1u << slot)); chip->overlayNow[slot] = -1; if (was >= 0) last = (uint8_t)was; v9990_touch(); return; }
    unsigned used = 1u << last;
    for (int i = 0; i < V9990_OVERLAYS; i++) if (chip->overlayNow[i] >= 0) used |= 1u << chip->overlayNow[i];
    const int n = __builtin_ctz(~used);         // (ten of them, eight slots: there is one)
    auto &o = chip->overlays[n];
    o.x = x; o.y = y; o.w = w; o.h = h; o.key = key; o.stride = stride; o.twice = twice; o.wide = bits == 16; o.rows = (uint8_t)(bits >> 8); o.image = image; o.lo = lo; o.hi = hi;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);    // (whole before the line drawer's interrupt can see it)
    chip->overlayNow[slot] = (int8_t)n;
    if (was >= 0) last = (uint8_t)was;
    chip->overlayMask = (uint8_t)(chip->overlayMask | 1u << slot);
    if (front) v9990_overlay_front(slot);
    v9990_touch();
}
void v9990_overlay_move(int slot, const uint8_t *from, const uint8_t *to, uint32_t size) {
    if (!chip || slot < 0 || slot >= V9990_OVERLAYS || chip->overlayNow[slot] < 0) return;
    const auto o = chip->overlays[chip->overlayNow[slot]];
    if (o.rows || o.lo < from || o.lo >= from + size) return;
    v9990_overlay(slot, o.key, o.x, o.y, o.w, o.h, o.twice, o.wide ? 16 : 8, o.lo - from + to, o.hi - from + to, o.stride, o.image, false);
}
// (from the scan-out's interrupt, as a new picture's first row is due: in place, so that nothing the main loop is at is touched)
void v9990_overlay_from(int slot, const uint8_t *lo, const uint8_t *hi, int stride, int rows) {
    if (!chip || slot < 0 || slot >= V9990_OVERLAYS || chip->overlayNow[slot] < 0) return;
    auto &o = chip->overlays[chip->overlayNow[slot]];
    if (!o.rows != !rows || (!rows && o.stride != stride)) return;      // (not told of its new kind yet)
    o.stride = (int16_t)stride; o.rows = (uint8_t)rows; o.lo = lo; o.hi = hi;
}
void v9990_overlay_alone(int slot, bool on) { if (chip && slot >= 0 && slot < V9990_OVERLAYS) chip->overlayAlone = (uint8_t)((chip->overlayAlone & ~(1u << slot)) | (on ? 1u << slot : 0u)); }
void v9990_overlay_front(int slot) {
    if (!chip) return;
    if (slot < 0) { chip->overlayOrder = 0x37654210u; return; }
    uint32_t to = (uint32_t)slot, n = 4;        // (one word: a row has the old order or the new)
    for (uint32_t k = chip->overlayOrder, i = 0; i < V9990_OVERLAYS; i++, k >>= 4) if ((int)(k & 15) != slot) { to |= (k & 15) << n; n += 4; }
    chip->overlayOrder = to;
}
static bool overlay_mode(void) { return chip && chip->overlayAny() && chip->reg(6) >> 6 == 2 && chip->bitsPerDot() == 4; }
bool v9990_overlay_shown(void) { return overlay_mode() && chip->displaying() && !v9990_overlay_lost; }
int v9990_even(void) {
    if (!chip || splash_on || chip->reg(6) >> 6 != 2 || chip->bitsPerDot() > 4) return 0;
    const int dots = chip->raster.visibleDots();
    return dots == 568 ? 1 : dots == 768 || dots == 384 ? 2 : dots == 1136 ? 3 : 0;
}
// a row of `width` dots in such a mode: its own dots `n` across (twice each if they are 384), from dot `at`
static int even_dots(int width, int *at) {
    const int n = v9990_even() == 1 && width > 568 ? 568 : width;
    *at = (width - n) / 2;
    return n;
}
uint8_t v9990_live_all;                         // every mode's rows made as they are sent (kind 3): the console's "live 2"
static int depth_now(void) {
    const int dots = chip->raster.visibleDots(), bpp = chip->bitsPerDot(), plan = chip->reg(13) >> 6;
    if (dots <= 0 || dots > LINE_DOTS) return 0;
    if (v9990_live_all) return 3;
    if (overlay_mode() && dots <= 1024) return 3;   // (its colours are more than the palette's)
    if (const int e = v9990_even()) return e == 3 ? 3 : 4;   // (1024 dots a row are too many for the frame buffer)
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
void v9990_render_even(uint8_t *dst, int width, int row, int rows) {
    static uint32_t *const words = line + LINE_DOTS - 768 / 4;   // (past what v9990_render_index and the core use of it: 768 of 1152)
    uint8_t *const b = (uint8_t *)words;
    int at;
    if (width > 768) return;                    // (more than there is room for: `at` below its table was once written over)
    const int n = even_dots(width, &at);
    const uint8_t edge = chip ? chip->reg(15) & 63 : 0;
    v9990_render_index(b + at, n, row, rows);
    for (int x = 0; x < at; x++) b[x] = b[width - 1 - x] = edge;
    for (int x = 0; x < width; x += 4, dst += 3) {
        uint32_t w = words[x / 4];
        if (w & 0xC0C0C0C0u) for (int k = 0; k < 4; k++) if (b[x + k] > 63) { w = (w & ~(0xFFu << 8 * k)) | (uint32_t)edge << 8 * k; }   // (black: the backdrop here)
        dst[0] = (uint8_t)(w | (w >> 2 & 0xC0));
        dst[1] = (uint8_t)((w >> 10 & 15) | (w >> 12 & 0xF0));
        dst[2] = (uint8_t)((w >> 20 & 3) | (w >> 22 & 0xFC));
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
// (twice, as the core's row drawers: E the SymbOS engine's copy)
static inline __attribute__((always_inline)) bool live_source(bool E, int row, int rows, const uint8_t **even, const uint8_t **odd, int *bytes, int *base) {
    if (!chip || !chip->displaying() || chip->rasterStale()) return false;
    int n = 0;
    const int b = E ? chip->rowBaseE(vline_of(row, rows), &n) : chip->rowBase(vline_of(row, rows), &n);
    if (b < 0 || n > 1024) return false;
    *even = &chip->vram[(size_t)(b >> 1)]; *odd = &chip->vram[(size_t)(0x40000 + (b >> 1))];
    *bytes = n / 2; *base = b;
    uint8_t *fast, *slow;
    v9990_vram_regions(&fast, &slow);
    return !(fast && *even >= fast && *even < fast + 0x20000);
}
UB_ROWS(2) bool v9990_live_source(int row, int rows, const uint8_t **even, const uint8_t **odd, int *bytes, int *base) { return live_source(false, row, rows, even, odd, bytes, base); }
UB_ENGINE_SYM bool v9990_live_source_e(int row, int rows, const uint8_t **even, const uint8_t **odd, int *bytes, int *base) { return live_source(true, row, rows, even, odd, bytes, base); }
void v9990_live_row(uint16_t *dst, int width, int row, int rows) { v9990_live_row_from(dst, width, row, rows, nullptr, nullptr, -1, nullptr); }
static inline __attribute__((always_inline)) int live_overlays(bool E, int row, int rows, const uint8_t *s0, const uint8_t *s1, v9990_ov_row_t ov[V9990_OVERLAYS], uint16_t run[V9990_OVERLAYS][V9990_OV_RUNS][2], uint8_t runs[V9990_OVERLAYS]) {
    if (!chip || !overlay_mode() || !chip->displaying() || chip->rasterStale()) return 0;
    int len = 0, n = 0;
    const int v = vline_of(row, rows), base = E ? chip->rowBaseE(v, &len) : chip->rowBase(v, &len);
    if (base < 0 || len <= 0) return 0;
    if (!s0) { s0 = &chip->vram[(size_t)(base >> 1)]; s1 = &chip->vram[(size_t)(0x40000 + (base >> 1))]; }
    uint8_t group[128];
    if (E) chip->overlayGroupsE(s0, s1, group); else chip->overlayGroups(s0, s1, group);
    for (uint32_t k = chip->overlayOrder, i = 0; i < V9990::OVERLAYS; i++, k >>= 4) {   // (from the front: those get the room)
        const int on = chip->overlayNow[k & 7];
        if (on < 0) continue;
        const V9990::Overlay &o = chip->overlays[on];
        const int ry = (o.image ? base / len : chip->overlayLine(v)) - o.y;
        if (ry < 0 || ry >= o.h) continue;
#if defined(UB_DEVICE) && UB_DEVICE
        if (o.rows && !E) continue;
#endif
        const int r = E ? chip->overlayRunsE(o, group, s0, s1, run[n], V9990_OV_RUNS) : chip->overlayRuns(o, group, s0, s1, run[n], V9990_OV_RUNS);
        if (!r) continue;                       // (all of it behind something)
        runs[n] = (uint8_t)r;
        if (o.rows) { ov[n].from = o.lo + ry * o.rows / o.h * o.stride; ov[n].odd = nullptr; ov[n].at = nullptr; ov[n++].bytes = o.stride; continue; }
        const int dots = o.twice ? (o.w + 1) >> 1 : o.w;
        ov[n].from = o.lo + ry * o.stride; ov[n].odd = o.hi + ry * o.stride; ov[n].at = nullptr;
        ov[n++].bytes = ((o.wide ? dots : (dots + 1) >> 1) + 3) & ~3;
    }
    return n;
}
UB_ROWS(4) int v9990_live_overlays(int row, int rows, const uint8_t *s0, const uint8_t *s1, v9990_ov_row_t ov[V9990_OVERLAYS], uint16_t run[V9990_OVERLAYS][V9990_OV_RUNS][2], uint8_t runs[V9990_OVERLAYS]) { return live_overlays(false, row, rows, s0, s1, ov, run, runs); }
UB_ENGINE_SYM int v9990_live_overlays_e(int row, int rows, const uint8_t *s0, const uint8_t *s1, v9990_ov_row_t ov[V9990_OVERLAYS], uint16_t run[V9990_OVERLAYS][V9990_OV_RUNS][2], uint8_t runs[V9990_OVERLAYS]) { return live_overlays(true, row, rows, s0, s1, ov, run, runs); }
static inline __attribute__((always_inline)) void live_row_from(bool E, uint16_t *dst, int width, int row, int rows, const uint8_t *s0, const uint8_t *s1, int sbase, const v9990_ov_row_t *ov) {
    if (!chip || !chip->displaying() || chip->rasterStale()) { for (int x = 0; x < width; x++) dst[x] = 0; return; }
    const int lines = chip->raster.visibleLines(), dots = chip->raster.visibleDots();
    if (dots <= 0 || dots > LINE_DOTS || lines <= 0) return;
    const int vline = lines > rows ? row + (lines - rows) / 2 : row * lines / rows;
    const int even = v9990_even();
    if (even == 3) {        // 1136 dots with its borders, made in the second half of the work space (the core uses the first), then its 1024 to the width
        // (dvi.c still has the last mode's rows for a picture: 1024 dots would run past theirs, into the engine's code where the ring ends)
        if (width != 640 && width != 720 && width != 800 && width < 1024) { for (int x = 0; x < width; x++) dst[x] = 0; return; }
        uint16_t *const own = (uint16_t *)line + LINE_DOTS;
        chip->overlayRows = ov;
        UB_V9990_NS::rowAsked = true; UB_V9990_NS::rowIs = own + 56;
        if (!(E ? chip->renderLine15E(vline, own, dots, s0, s1, sbase) : chip->renderLine15(vline, own, dots, s0, s1, sbase))) {
            chip->renderLine(vline, line);
            for (int x = 0; x < 1024; x++) {
                const uint32_t c = line[56 + x];
                const uint16_t v = (uint16_t)((c >> 8 & 0xf8) << 7 | (c & 0xf8) << 2 | (c >> 16 & 0xff) >> 3);
                __builtin_memcpy((uint8_t *)line + 2 * (56 + x), &v, 2);
            }
            dvi_fit1024(dst, (uint16_t *)line + 56, width);
        } else dvi_fit1024(dst, UB_V9990_NS::rowIs, width);
        return;
    }
    if (even) {             // its own dots, its borders wider
        int at;
        const int n = even_dots(width, &at);
        const uint8_t *const p = chip->palette.data() + 4 * (chip->reg(15) & 63);
        const uint16_t edge = (uint16_t)((p[1] & 31) << 10 | (p[0] & 31) << 5 | (p[2] & 31));
        for (int x = 0; x < at; x++) dst[x] = dst[width - 1 - x] = edge;
        dst += at; width = n;
    }
    chip->overlayRows = ov;
    if (E ? chip->renderLine15E(vline, dst, width, s0, s1, sbase) : chip->renderLine15(vline, dst, width, s0, s1, sbase)) return;
    chip->renderLine(vline, line);      // YJK, the pattern modes, cursors: the whole colour, then 5 bits each
    for (int x = 0; x < width; x++) {
        const uint32_t c = line[x * dots / width];
        const uint32_t r = c & 0xff, g = c >> 8 & 0xff, b = c >> 16 & 0xff;
        dst[x] = (uint16_t)((g & 0xf8) << 7 | (r & 0xf8) << 2 | b >> 3);
    }
}
UB_ROWS(6) void v9990_live_row_from(uint16_t *dst, int width, int row, int rows, const uint8_t *s0, const uint8_t *s1, int sbase, const v9990_ov_row_t *ov) { live_row_from(false, dst, width, row, rows, s0, s1, sbase, ov); }
UB_ENGINE_SYM void v9990_live_row_from_e(uint16_t *dst, int width, int row, int rows, const uint8_t *s0, const uint8_t *s1, int sbase, const v9990_ov_row_t *ov) { live_row_from(true, dst, width, row, rows, s0, s1, sbase, ov); }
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
