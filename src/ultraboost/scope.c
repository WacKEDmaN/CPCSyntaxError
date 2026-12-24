// scope.c - the sound's channels copied for the scope (scope.h)
#include "scope.h"
#include <string.h>
#if defined(UB_DEVICE) && UB_DEVICE
#include "pico.h"
#include "hardware/sync.h"
#define FAST(name) __not_in_flash_func(name)
#define barrier() __dmb()
#else
#define FAST(name) name
#define barrier() ((void)0)
#endif

volatile bool scope_live;
volatile uint32_t scope_pos;
uint8_t scope_slot[SCOPE_SRCS];
volatile uint8_t scope_heard[SCOPE_SRCS];
static volatile bool want;
static int16_t *ring;
static uint16_t ay_was[9];
static int32_t ay_sum[9], mix_half;

void scope_start(int16_t *mem) {
    scope_stop();
    memset(mem, 0, SCOPE_BYTES);
    memset(scope_slot, 255, sizeof scope_slot);
    memset((void *)scope_heard, 0, sizeof scope_heard);
    ring = mem;
    barrier();
    want = true;
}
void scope_stop(void) {
    want = false;
    barrier();
    while (scope_live) { }                      // (a block: 0.1 ms at the most)
}
void FAST(scope_begin)(void) {
    if (!want) return;
    scope_live = true;
    barrier();
    if (!want) scope_live = false;              // (stopped in between: core 0 may not have seen it live)
}
void FAST(scope_end)(void) {
    if (!scope_live) return;
    scope_pos++;
    barrier();
    scope_live = false;
}
__attribute__((optimize("Os"))) void FAST(scope_tap)(unsigned src, const int32_t o[8]) {
    const int32_t a = o[0] + o[1] + o[2] + o[3], b = o[4] + o[5] + o[6] + o[7];
    if ((uint32_t)(a + 64) > 128u || (uint32_t)(b + 64) > 128u) scope_heard[src] = 1;
    const unsigned s = scope_slot[src];
    if (s >= SCOPE_SLOTS) return;
    int16_t *const p = ring + s * SCOPE_LEN + (scope_pos * 2u) % SCOPE_LEN;
    p[0] = (int16_t)(a >> 2); p[1] = (int16_t)(b >> 2);
}
__attribute__((optimize("Os"))) void FAST(scope_ay)(unsigned k, const uint32_t psg[3], const uint32_t r[3], const uint32_t l[3]) {
    const uint32_t *const chip[3] = { psg, r, l };
    for (unsigned i = 0; i < 9; i++) {
        const uint32_t v = chip[i / 3][i % 3];
        if (v != ay_was[i]) { ay_was[i] = (uint16_t)v; scope_heard[SCOPE_PSG + i] = 1; }   // (a steady level is no sound)
        ay_sum[i] += (int32_t)v;
        if ((k & 3) != 3) continue;
        const unsigned s = scope_slot[SCOPE_PSG + i];
        if (s < SCOPE_SLOTS) ring[s * SCOPE_LEN + (scope_pos * 2u + (k >> 2)) % SCOPE_LEN] = (int16_t)(ay_sum[i] >> 2);
        ay_sum[i] = 0;
    }
}
void FAST(scope_mix)(unsigned k, int32_t both) {
    if (!(k & 1)) { mix_half = both; return; }
    ring[SCOPE_SLOTS * SCOPE_LEN + (scope_pos * 4u + (k >> 1)) % SCOPE_MIX] = (int16_t)((mix_half + both) >> 2);
}
