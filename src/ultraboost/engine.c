// engine.c - loads the engines (engine.h)
#include "engine.h"
#include "cpcvid.h"
#include "copro.h"
#include "hal.h"
#include "opl4.h"
#include "opl4io.h"
#include "film.h"
#include "prog.h"
#include <string.h>
#if defined(UB_DEVICE) && UB_DEVICE
#include "hardware/sync.h"
#include "dvi.h"
#include "v9990_port.h"
extern uint8_t __place_3d[], __place_3d_data[], __place_3d_end[], __place_3d_at[];   // code, then data
extern uint8_t __place_opl4[], __place_opl4_data[], __place_opl4_end[], __place_opl4_at[], __place_end[];
extern uint8_t __engine_area[], __engine_end[], __engine_sym_at[], __engine_sym_size[], __engine_film[], __engine_film_at[], __engine_film_end[];
#endif

volatile uint8_t engine_want, engine_now;

void engine_ask(int e) {
    if (e < 0 || e >= ENGINES || (e && cpcvid_screen)) return;
    engine_want = (uint8_t)e;
}

#if defined(UB_DEVICE) && UB_DEVICE
uint32_t engine_room(void) { return engine_now ? place_size(!opl4_on) + (uint32_t)(__engine_end - __engine_area) - (uint32_t)__engine_sym_size - DVI_ENGINE_FETCH : 0; }

// The picture's memory changes hands at the start of a picture (dvi.c), so a change is a few steps, one a call:
// asked for, then two pictures on (nothing drawn or fetched before is still being written) the copy.
void engine_task(void) {
    static bool changing;
    if (place_opl4_want) { place_opl4_want = 0; place_opl4_back(); }
    if (engine_want && (cpcvid_screen || dvi_test)) engine_want = ENGINE_NORMAL;   // (they need the frame buffer)
    if (changing) {
        if (!dvi_small_is()) return;
        changing = false;
        if (dvi_small) {
            const uint32_t n = (uint32_t)__engine_sym_size;
            memset(__engine_area + n - 16, 0, (uint32_t)(__engine_end - __engine_area) - n + 16u);
            memcpy(__engine_area, __engine_sym_at, (size_t)(__engine_film - __engine_area));
            memcpy(__engine_film, __engine_film_at, (size_t)(__engine_film_end - __engine_film));
            __dsb(); __isb();
            engine_now = ENGINE_SYMBOS;
            dvi_engine_rows = true;
        } else v9990_live_all = 0;
        return;
    }
    if (engine_want == engine_now) return;
    if (engine_now) prog_engine_gone();
    film_let_go();                      // (core 1 runs only the film's part of an engine)
    // (here no interrupt of this core is half way through the engine's code)
    dvi_engine_rows = false;
    engine_now = ENGINE_NORMAL;
    if (engine_want) v9990_live_all = 1;
    dvi_small = engine_want != ENGINE_NORMAL;
    changing = true;
}
#else
// The emulator draws the V9990 its own way: only what a program sees
uint32_t engine_room(void) { return engine_now ? 18 * 1024 + place_size(!opl4_on) : 0; }
void engine_task(void) {
    if (place_opl4_want) { place_opl4_want = 0; place_opl4_back(); }
    if (cpcvid_screen) engine_want = ENGINE_NORMAL;
    engine_now = engine_want;
}
#endif

// ---------------------------------------------------------------- the second place (engine.h)
place_out_t place_out;
volatile uint8_t place_opl4_want, place_opl4_in[2];
uint32_t place_lent;
uint8_t place_test;

#if defined(UB_DEVICE) && UB_DEVICE
#define P3_DATA  __place_3d_data
#define P3_BYTES ((uint32_t)(__place_3d_end - __place_3d_data))
static void code_in(uint8_t *to, const uint8_t *end, const uint8_t *from) { memcpy(to, from, (size_t)(end - to)); __dsb(); __isb(); }
static void guard(bool out) { (void)out; }
static void guard_opl4(bool out) { (void)out; }
uint32_t place_size(bool opl4) { return (uint32_t)((opl4 ? __place_end : __place_3d_end) - __place_3d); }
void place_init(void) {
    code_in(__place_3d, __place_3d_data, __place_3d_at);
    code_in(__place_opl4, __place_opl4_data, __place_opl4_at);
    memset(P3_DATA, 0, P3_BYTES);
    memset(__place_opl4_data, 0, (size_t)(__place_opl4_end - __place_opl4_data));
}
static void code_3d(void) { code_in(__place_3d, __place_3d_data, __place_3d_at); }
static void code_opl4(void) {
    code_in(__place_opl4, __place_opl4_data, __place_opl4_at);
    memset(__place_opl4_data, 0, (size_t)(__place_opl4_end - __place_opl4_data));
}
static uint8_t *area(void) { return __place_3d; }
#else
// The emulator: only the data has a place (pages of its own). While it is lent they are no one's: anything that uses it
// without asking stops the program there and then
#if defined(_WIN32) && defined(__GNUC__)
#include <windows.h>
static uint8_t p3_a[4096] __attribute__((section(".ub3d$a"), aligned(4096))) = { 1 };
static uint8_t p3_z[4096] __attribute__((section(".ub3d$z"), aligned(4096))) = { 1 };
static uint8_t po_a[4096] __attribute__((section(".ubopl$a"), aligned(4096))) = { 1 };
static uint8_t po_z[4096] __attribute__((section(".ubopl$z"), aligned(4096))) = { 1 };
#define P3_DATA (p3_a + 4096)
#define P3_BYTES ((uint32_t)(p3_z - P3_DATA))
static void guard(bool out) { DWORD was; VirtualProtect(P3_DATA, P3_BYTES, out ? PAGE_NOACCESS : PAGE_READWRITE, &was); }
static void guard_opl4(bool out) { DWORD was; VirtualProtect(po_a + 4096, (size_t)(po_z - po_a) - 4096, out ? PAGE_NOACCESS : PAGE_READWRITE, &was); }
#else
static uint8_t p3_none[4];
#define P3_DATA p3_none
#define P3_BYTES 4u
static void guard(bool out) { (void)out; }
static void guard_opl4(bool out) { (void)out; }
#endif
uint32_t place_size(bool opl4) { return opl4 ? 80 * 1024 : 66 * 1024; }
void place_init(void) { }
static void code_3d(void) { }
static void code_opl4(void) { }
static uint8_t *area(void) { return P3_DATA; }
#endif

bool place_lend(uint8_t **at, uint32_t *n, bool opl4) {
    if (!place_out.away) {
        if (!copro_idle_3d()) return false;
        memcpy(hal_card_memory() + PLACE_MEM, P3_DATA, P3_BYTES);
        place_out.away = 1;
    }
    if (opl4 && !place_out.opl4) {
        if (opl4_on) return false;
        place_opl4_away(true);
        if (opl4_on) { place_opl4_back(); return false; }
    }
    *at = area(); *n = place_size(opl4);
    return true;
}
void place_3d_back(void) {
    if (place_out.away) {
        film_let_go();
        prog_let_go();
        guard(false);
        code_3d();
        memcpy(P3_DATA, hal_card_memory() + PLACE_MEM, P3_BYTES);
        place_out.away = 0;
        place_lent++;
    }
    if (place_out.reset) { place_out.reset = 0; __atomic_thread_fence(__ATOMIC_SEQ_CST); copro_reset_3d(); }
}
// Away: core 1 told, and waited for if it is in the chip's code
void place_opl4_away(bool away) {
    place_out.opl4 = away;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    while (place_opl4_in[0] | place_opl4_in[1]) { }
}
void place_opl4_back(void) {
    if (!place_out.opl4) return;
    guard_opl4(false);
    code_opl4();
    opl4_back();
    place_lent++;
}
// The test: out it goes, and rubbish in its place (code: an undefined instruction)
void place_try(void) {
    uint8_t *at; uint32_t n;
    if (place_out.away || !(place_lend(&at, &n, true) || place_lend(&at, &n, false))) return;
#if defined(UB_DEVICE) && UB_DEVICE
    memset(at, 0xDE, n);
#else
    guard(true);
    if (place_out.opl4) guard_opl4(true);
#endif
}
