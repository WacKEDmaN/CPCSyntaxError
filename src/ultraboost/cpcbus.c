// cpcbus.c - the card in control of the CPC's bus (cpcbus.h). The rules are here, the pins in
// hal_bus.c (the emulator: emulator/src/core/ultraboost.cpp).
//
//  - Nothing is driven but in a hold: hal_bus_take has /BUSAK low first, hal_bus_give lets every
//    line go before the Z80 has the bus back.
//  - Reads give the RAM, not a ROM over it: the ROMs are switched off for the read, and the ROM and
//    banking settings are put back in the same hold.
//  - No hold while a disc transfer or the tape goes on: both are timed by the program.
#include "cpcbus.h"

#include "cpcvid.h"
#include "copro.h"
#include "hal.h"

#define CHUNK 380u                      // bytes a hold at most (2.6 us each)

static union { uint8_t b[CHUNK]; uint32_t w[CHUNK]; } *mem;     // a hold's bytes in SRAM (no waiting for the PSRAM in it): the coprocessor's
                                        // scratch, no command of its own running while a job does
static uint32_t have, used_up;          // LIST: how many of them there are, and are written
static bool tried;                      // LIST: the bus answers (asked before the list is, so nothing is lost)

static cpcbus_job_t job;
static volatile bool on;
static int result;
static uint32_t next_at, since;         // us: when the next hold may start; waiting since
static bool waiting;
volatile uint8_t cpcbus_banks;
cpcbus_stats_t cpcbus_stats;

static volatile uint32_t used_at;       // us: the disc controller's last access, or the tape motor going off
static volatile bool used, tape_on;

static uint32_t UB_FAST(now_us)(void) { return (uint32_t)(hal_now_cycles() / 4); }

void cpcbus_init(void) { on = false; cpcbus_banks = 0; cpcbus_booted(); }
void cpcbus_booted(void) { used = false; tape_on = false; }
void cpcbus_cancel(void) { on = false; }
bool cpcbus_busy(void) { return on; }
int cpcbus_result(void) { return result; }

// (the firmware's keyboard scan sets the PPI's mode, which stops the motor, and starts it again a few us
// later: so off is only off after CPCBUS_QUIET_US)
static inline void motor(bool m) {
    if (tape_on && !m) { used_at = now_us(); used = true; }
    tape_on = m;
}

void UB_FAST(cpcbus_saw_io)(uint16_t a, uint8_t data, bool is_read) {
    if ((a & 0x0580) == 0x0100) { used_at = now_us(); used = true; }      // &FB7E, &FB7F (A10 = 0, A8 = 1, A7 = 0)
    else if (!is_read && !(a & 0x0800)) {                                       // the PPI (A11 = 0)
        if ((a & 0x0300) == 0x0200) motor((data & 0x10) != 0);                  // port C: bit 4 the motor
        else if ((a & 0x0300) == 0x0300) {                                      // its control
            if (data & 0x80) motor(false);                                      // a mode set clears the ports
            else if ((data & 0x0E) == 0x08) motor((data & 1) != 0);             // bit 4 set or cleared by itself
        }
    }
}

void cpcbus_start(const cpcbus_job_t *j) {
    job = *j;
    result = CPCBUS_OK;
    waiting = false;
    mem = copro_small_scratch();
    have = used_up = 0;
    tried = false;
    const uint32_t t = now_us();        // (the Z80 has its turn after the job before, too)
    if (next_at - t > CPCBUS_GAP_US) next_at = t;
    on = true;
}

// The byte at &4000 with the banks in and out, all put back: is what is written with bank 4 in
// still there after a write to the main RAM? (True as well for a RAM card that lets its writes
// through to the CPC's own RAM: a 464's.) In a hold.
static void UB_FAST(look_for_banks)(uint8_t cfg) {
    hal_bus_out(0x7F00, 0xC0);
    const uint8_t a = hal_bus_read(0x4000);
    hal_bus_out(0x7F00, 0xC4);
    const uint8_t b = hal_bus_read(0x4000);
    const uint8_t x = (uint8_t)(b ^ 0x5A);
    hal_bus_write(0x4000, x);
    hal_bus_out(0x7F00, 0xC0);
    hal_bus_write(0x4000, (uint8_t)~x);
    hal_bus_out(0x7F00, 0xC4);
    const bool there = hal_bus_read(0x4000) == x;
    if (there) hal_bus_write(0x4000, b);
    hal_bus_out(0x7F00, 0xC0);
    hal_bus_write(0x4000, a);
    hal_bus_out(0x7F00, cfg);
    cpcbus_banks = there ? 2 : 1;
    cpcvid_no_banks = !there;
}

static bool over(int r) { result = r; on = false; return true; }

bool UB_FAST(cpcbus_step)(void) {
    if (!on) return true;
    if (job.kind == CPCBUS_LIST && !tried) {
        const uint32_t t = now_us();
        if ((int32_t)(t - next_at) < 0) return false;
        if (tape_on || (used && (int32_t)(t - used_at) < (int32_t)CPCBUS_QUIET_US)) return over(CPCBUS_IN_USE);
        const int got = hal_bus_take();
        if (got < 0) return false;
        if (!got) { cpcbus_stats.no_answer++; return over(CPCBUS_NO_ANSWER); }
        hal_bus_give();
        tried = true;
    }
    if (job.kind == CPCBUS_LIST && used_up == have) {       // (looked for while the Z80 runs)
        used_up = 0;
        have = job.list(mem->w, CHUNK);
        if (!have) return over(CPCBUS_OK);
    }
    const uint32_t t = now_us();
    if ((int32_t)(t - next_at) < 0) return false;
    if (tape_on || (used && (int32_t)(t - used_at) < (int32_t)CPCBUS_QUIET_US)) {
        if (job.at_once) return over(CPCBUS_IN_USE);
        if (!waiting) { waiting = true; since = t; }
        return t - since > CPCBUS_WAIT_US ? over(CPCBUS_IN_USE) : false;
    }
    waiting = false;
    used = false;
    const bool look = job.kind == CPCBUS_LOOK || (job.bank != CPCBUS_AS_IS && !cpcbus_banks);
    if (!look && job.bank != CPCBUS_AS_IS && cpcbus_banks == 1) return over(CPCBUS_NO_BANKS);
    uint32_t n = look ? 0 : job.n < CHUNK ? job.n : CHUNK, done = 0;
    if (job.kind == CPCBUS_LIST) n = have - used_up;
    if (job.kind == CPCBUS_PUT) for (uint32_t i = 0; i < n; i++) mem->b[i] = job.card[i];

    const int got = hal_bus_take();
    if (got < 0) return false;          // (not now)
    if (!got) { cpcbus_stats.no_answer++; return over(CPCBUS_NO_ANSWER); }
    const uint32_t t0 = now_us();
    const bool roms = job.kind == CPCBUS_GET, banks = !look && job.bank != CPCBUS_AS_IS;
    uint8_t cfg = 0xC0, rom = 0x81;
    bool ok = true;
    if (look || roms || banks) {        // what the program has set now, everything it wrote looked at
        ok = hal_bus_settle();
        cfg = cpcvid_ga_ram; rom = cpcvid_ga_rom;
    }
    if (ok) {
        if (look) look_for_banks(cfg);
        else {
            if (roms) hal_bus_out(0x7F00, (uint8_t)(rom | 0x0C));   // both ROMs off, the mode as it is
            if (banks) hal_bus_out(0x7F00, (uint8_t)(0xC0 | (job.bank & 7)));
            for (; on && done < n && ((done & 3u) || now_us() - t0 < CPCBUS_HOLD_US - 20u); done++) {
                const uint16_t at = (uint16_t)(job.cpc + done);
                if (job.kind == CPCBUS_GET) mem->b[done] = hal_bus_read(at);
                else if (job.kind == CPCBUS_LIST) hal_bus_write((uint16_t)(mem->w[used_up + done] >> 8), (uint8_t)mem->w[used_up + done]);
                else hal_bus_write(at, job.kind == CPCBUS_PUT ? mem->b[done] : job.value);
            }
            if (banks) hal_bus_out(0x7F00, cfg);
            if (roms) hal_bus_out(0x7F00, rom);
        }
    }
    const uint32_t held = now_us() - t0;
    hal_bus_give();

    cpcbus_stats.holds++;
    cpcbus_stats.bytes += done;
    if (held > cpcbus_stats.hold_max_us) cpcbus_stats.hold_max_us = held;
    if (job.kind == CPCBUS_GET) for (uint32_t i = 0; i < done; i++) job.card[i] = mem->b[i];
    if (look && ok) {
        if (job.kind == CPCBUS_LOOK) return over(CPCBUS_OK);
        if (cpcbus_banks != 2) return over(CPCBUS_NO_BANKS);
    }
    if (job.kind == CPCBUS_LIST) {
        used_up += done;
        next_at = now_us() + CPCBUS_GAP_US;
        return !on;                     // (cancelled meanwhile)
    }
    job.card += job.kind == CPCBUS_FILL ? 0 : done;
    job.cpc = (uint16_t)(job.cpc + done);
    job.n -= done;
    next_at = now_us() + CPCBUS_GAP_US;
    if (!on) return true;               // (cancelled meanwhile)
    return !look && !job.n ? over(CPCBUS_OK) : false;
}
