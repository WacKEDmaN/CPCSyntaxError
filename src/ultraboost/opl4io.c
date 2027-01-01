// opl4io.c - the OPL4's ports, timers and write queue (opl4io.h)
#include "opl4io.h"
#include "engine.h"
#include "opl4.h"
#include "song.h"
#include "bus.h"
#include "hal.h"

#if defined(UB_DEVICE) && UB_DEVICE
#include "pico.h"
#include "psram.h"
#define FAST(name) __not_in_flash_func(name)
#define OQ 128u
#else
#define FAST(name) name
#define OQ 16384u
#define __compiler_memory_barrier() ((void)0)
#endif

volatile bool opl4_on;
volatile uint32_t opl4_ticks, opl4_ticks_max, opl4_full;

// a write in 4 bytes: b31-18 its time (in 64ths of a bus tick: 87 ms round), b17 the sample part, b16-8 the register, b7-0 the value
static uint32_t oq[OQ];
static uint32_t oq_in, oq_out;                  // (core 1 is both ends)
static uint16_t fm_adr;
static uint8_t pcm_adr, pcm_mode, new2;
static uint32_t mem_adr;
static uint8_t t_ctl, t_flags, t_val[2];
static uint32_t t_end[2];
#define T1_TICKS_X10 9694u                      // 80.8 us, a tenth of a bus tick each

static void stage_status(void) {
    const uint8_t s = (uint8_t)(t_flags | (t_flags ? 0x80 : 0));
    bus_set_read(0xC4, s); bus_set_read(0xC6, s);
}
static void stage_pcm(void) {                   // what a read of &FF7F gives
    uint8_t v;
    if (pcm_adr == 6) { const uint8_t *p = opl4_mem(mem_adr); v = p ? *p : 0xFF; }
    else if (pcm_adr == 2) v = (uint8_t)((pcm_mode & 0x1F) | 0x20);   // (b7-5: 001, a YMF278)
    else v = opl4_pcm_read(pcm_adr);
    bus_set_read(0x7F, v);
}
static uint32_t period(int k) { return (256u - t_val[k]) * T1_TICKS_X10 * (k ? 4u : 1u) / 10u; }

static void apply(uint32_t e) { opl4_bus_write(e >> 8 & 0x3FF, (uint8_t)e); }
static void FAST(put)(uint32_t t, uint32_t what) {
    PLACE_OPL4_IN();
    if (oq_in - oq_out >= OQ) { apply(oq[oq_out % OQ]); oq_out++; opl4_full++; }   // (full: the oldest at once, none lost)
    oq[oq_in++ % OQ] = (t >> 6) << 18 | what;
    opl4_on = true;
    PLACE_OPL4_OUT();
}

void opl4io_reset(void) {
    oq_in = oq_out = 0;
    fm_adr = 0; pcm_adr = pcm_mode = new2 = 0; mem_adr = 0; t_ctl = t_flags = 0;
    opl4_on = false;
    PLACE_OPL4_IN();
    song_stop_now();
    opl4_reset();
    PLACE_OPL4_OUT();
    stage_status(); stage_pcm();
}
void opl4io_init(void) {
#if defined(UB_DEVICE) && UB_DEVICE
    uint8_t *ram = (uint8_t *)PSRAM_BASE_ADDR + OPL4_WAVE_AT;   // (through the cache: samples are read in runs)
#else
    uint8_t *ram = hal_card_memory() + OPL4_WAVE_AT;
#endif
    opl4_init(hal_wave_rom(), ram, OPL4_WAVE_SIZE);
}

__attribute__((optimize("Os"))) bool FAST(opl4io_write)(uint16_t a, uint8_t d, uint32_t t) {
    switch (a) {
    case 0x3FC4: fm_adr = d; return true;
    case 0x3FC6: fm_adr = 0x100 | d; return true;
    case 0x3FC5: case 0x3FC7:
        if (fm_adr == 0x105) new2 = d >> 1 & 1;
        if (fm_adr == 2 || fm_adr == 3) t_val[fm_adr - 2] = d;
        else if (fm_adr == 4) {
            if (d & 0x80) t_flags = 0;
            else {
                for (int k = 0; k < 2; k++) if ((d & 1 << k) && !(t_ctl & 1 << k)) t_end[k] = t + period(k);
                t_ctl = d;
                if (d & 0x40) t_flags &= (uint8_t)~0x40;
                if (d & 0x20) t_flags &= (uint8_t)~0x20;
            }
            stage_status();
        } else put(t, (uint32_t)fm_adr << 8 | d);
        return true;
    case 0x3F7E: pcm_adr = d; stage_pcm(); return true;
    case 0x3F7F:
        if (!new2) return true;                 // (an OPL3 until the program says otherwise)
        switch (pcm_adr) {
        case 2: pcm_mode = d; put(t, 1u << 17 | 2u << 8 | d); break;
        case 3: mem_adr = (mem_adr & 0x00FFFFu) | (d & 63u) << 16; break;
        case 4: mem_adr = (mem_adr & 0x3F00FFu) | (uint32_t)d << 8; break;
        case 5: mem_adr = (mem_adr & 0x3FFF00u) | d; break;
        case 6:
            if (mem_adr >= OPL4_RAM) { uint8_t *p = opl4_mem(mem_adr); if (p) *p = d; }
            mem_adr = (mem_adr + 1) & 0x3FFFFFu;
            break;
        default: put(t, 1u << 17 | (uint32_t)pcm_adr << 8 | d); break;
        }
        return true;
    default: return false;
    }
}
__attribute__((optimize("Os"))) void FAST(opl4io_after_read)(uint16_t a) {
    if (a == 0x3F7F) { if (pcm_adr == 6) mem_adr = (mem_adr + 1) & 0x3FFFFFu; stage_pcm(); }
}
__attribute__((optimize("Os"))) void FAST(opl4io_poll)(void) {
    if (!(t_ctl & 3)) return;
    const uint32_t now = bus_now();
    for (int k = 0; k < 2; k++) if ((t_ctl & 1 << k) && (int32_t)(now - t_end[k]) >= 0) {
        t_end[k] += period(k);
        if ((int32_t)(now - t_end[k]) >= 0) t_end[k] = now + period(k);
        const uint8_t f = k ? 0x20 : 0x40;
        if (!(t_ctl & f) && !(t_flags & f)) { t_flags |= f; stage_status(); }
    }
}
void FAST(opl4io_block)(int32_t out[8][2], uint32_t t) {
    if (!opl4_on) return;
    PLACE_OPL4_IN();
    const uint32_t t0 = bus_now();
    while (oq_out != oq_in) {
        const uint32_t e = oq[oq_out % OQ];
        if ((int16_t)(uint16_t)(((e >> 18) - (t >> 6)) << 2) > 0) break;   // (14 bits of time)
        apply(e);
        oq_out++;
    }
    if (place_out.opl4) place_opl4_want = 1;    // (its place is lent: heard from when core 0 has brought it back)
    else { song_block(); opl4_block(out); }
    PLACE_OPL4_OUT();
    const uint32_t took = bus_now() - t0;
    opl4_ticks += took;
    if (took > opl4_ticks_max) opl4_ticks_max = took;
}
