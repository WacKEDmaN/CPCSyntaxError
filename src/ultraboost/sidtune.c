// sidtune.c - a C64 tune's own 6502 code run on the card, for its SID (sidtune.h)
#include "sidtune.h"
#include <string.h>
#include "bus.h"
#include "hal.h"
#include "sound.h"
#if defined(UB_DEVICE) && UB_DEVICE
#include "psram.h"
#endif

#if defined(UB_DEVICE) && UB_DEVICE
#include "pico.h"
#define SLICE 400u                              // instructions a poll on core 1 (about 50 us: its bus waits meanwhile)
#else
#define SLICE 0xFFFFFFFFu                       // (the emulator: all that is due at once)
#define __compiler_memory_barrier() ((void)0)
#endif

#define C64_HZ 985248u
#define TICKS_PER_CYCLE_Q8 ((uint32_t)((uint64_t)BUS_TICK_HZ * 256u / C64_HZ))   // bus ticks a 6502 cycle, Q8 (12.18)
#define SENTINEL 0xFFF0u                        // the return address of every call made (never run)
#define INIT_MAX 20000000u                      // instructions an init may take (some unpack themselves)
#define PLAY_MAX 400000u                        // and a play call (a 50 Hz frame is 19700 cycles)

static uint8_t zp[512];                         // pages 0 and 1 (the most used) in SRAM; the rest in card memory
static uint8_t *ram;                            // the C64's 64K (card memory: SIDTUNE_RAM)
static struct {
    uint16_t pc;
    uint8_t a, x, y, s, p;
} c;
static volatile bool active;                    // core 1 may run it
static volatile bool in_poll;                   // core 1 is in sidtune_poll now
static volatile uint8_t quiet_req;              // the SID to be made quiet (by core 1: the write queue is its alone); 2: and at the C64's clock
static volatile uint8_t state = SIDTUNE_STOPPED, err;
static volatile uint32_t frames;
static uint8_t phase;                           // 0 nothing, 1 a call running, 2 waiting for the next frame
static uint32_t call_left;                      // instructions the running call may still take
static uint32_t cycles;                         // 6502 cycles into the running call
static uint32_t frame_t, period;                // the running call's start (bus ticks), between calls
static uint16_t play_addr;
static bool irq_play, kernal_irq;               // played by its interrupt handler; through $0314 (the KERNAL's)
static uint16_t cia_timer;
static uint32_t lfsr = 0x7FFFF8u;
static uint16_t rate_hz;
volatile uint32_t sidtune_ticks;

// RSID tunes: a real C64 program (its init may never return; interrupts play it), so the C64 is run in
// real time, its 6502 held to 985248 cycles a second of the card's clock, with what such tunes lean on:
// CIA 1's and CIA 2's timer A (interrupts and NMIs), the VIC-II's raster line and raster interrupt (PAL:
// 312 lines of 63 cycles), the KERNAL's interrupt way in ($0314, $0318: A X Y kept) and out ($EA31 $EA81 $FEBC)
#define RT_LINE 63u
#define RT_FRAME (63u * 312u)
typedef struct { uint16_t latch; int32_t cnt; uint8_t cra, mask, flags; } cia_t;
static bool rt;                                 // this tune is run so
static uint64_t rt_cyc, rt_due;                 // its cycles run; the cycles due by now
static uint32_t rt_last, rt_rem, rt_now;        // the poll's time last and now (bus ticks); the remainder converting them
static cia_t cia1, cia2;
static uint16_t ras_cmp;                        // the raster interrupt's line
static uint16_t ras_line, ras_cyc;              // the raster line now, and its cycle (counted on: no division)
static bool idle_hit;                           // a JMP to itself just run (waiting for an interrupt)
static uint8_t vic_en, vic_flags;
static bool nmi_was;

void sound_sid_queue(uint32_t t, unsigned reg, uint8_t v);   // sound.c

// ---------------------------------------------------------------- memory
static inline uint32_t rt_line(void) { return ras_line; }
static uint8_t cia_rd(cia_t *t, unsigned r) {
    switch (r) {
    case 4: return (uint8_t)t->cnt;
    case 5: return (uint8_t)(t->cnt >> 8);
    case 0xD: { const uint8_t v = (uint8_t)(t->flags | ((t->flags & t->mask) ? 0x80 : 0)); t->flags = 0; return v; }
    case 0xE: return t->cra;
    default: return 0xFF;
    }
}
static void cia_wr(cia_t *t, unsigned r, uint8_t v) {
    switch (r) {
    case 4: t->latch = (uint16_t)((t->latch & 0xFF00) | v); break;
    case 5: t->latch = (uint16_t)((t->latch & 0x00FF) | v << 8); if (!(t->cra & 1)) t->cnt = t->latch; break;
    case 0xD: if (v & 0x80) t->mask |= v & 0x1F; else t->mask &= (uint8_t)~v; break;
    case 0xE: t->cra = v & 0xEF; if (v & 0x10) t->cnt = t->latch; break;   // (bit 4: load the latch now)
    default: break;
    }
}
static inline uint8_t io_rd(uint16_t a) {
    if (rt) {
        if (a == 0xD012) return (uint8_t)rt_line();
        if (a == 0xD011) return (uint8_t)((ram[a] & 0x7F) | (rt_line() > 255 ? 0x80 : 0));
        if (a == 0xD019) return (uint8_t)(vic_flags | ((vic_flags & vic_en) ? 0x80 : 0) | 0x70);
        if ((a & 0xFF00) == 0xDC00) return cia_rd(&cia1, a & 15);
        if ((a & 0xFF00) == 0xDD00) return (a & 15) >= 4 ? cia_rd(&cia2, a & 15) : ram[a];
    }
    if (a >= 0xD400 && a < 0xD800) {
        const unsigned r = a & 0x1F;
        if (r == 0x1B) {                        // OSC3: something that moves (players take noise from it)
            lfsr = ((lfsr << 1) | (((lfsr >> 22) ^ (lfsr >> 17)) & 1u)) & 0x7FFFFFu;
            return (uint8_t)lfsr;
        }
        return 0;
    }
    if (a == 0xD012) return ++ram[0xD012];      // the raster line: moving, so a wait on it ends
    if (a == 0xDC0D || a == 0xD019) return 0x81;   // an interrupt's cause: the timer's (or the raster's), as handlers expect
    return ram[a];
}
// the I/O chips are at $D000-$DFFF only as the processor port ($01) says: CHAREN set and the ROMs not all out
// (otherwise RAM there: a tune can keep its data under the I/O, and switch it out to read it)
static inline bool io_in(void) { return (zp[1] & 4) && (zp[1] & 3); }
static inline uint8_t rd(uint16_t a) {
    if (a < 0x200) return zp[a];
    if ((a & 0xF000) == 0xD000 && io_in()) return io_rd(a);
    return ram[a];
}
static inline void wr(uint16_t a, uint8_t v) {
    if (a < 0x200) { zp[a] = v; return; }
    if ((a & 0xF000) == 0xD000 && !io_in()) { ram[a] = v; return; }
    if (a >= 0xD400 && a < 0xD800) {
        const unsigned r = a & 0x1F;
        if (r >= 25) return;
        if (rt) {                               // its time: now, less how far its cycles are behind now's
            const uint64_t lag = rt_due > rt_cyc ? rt_due - rt_cyc : 0;
            sound_sid_queue(rt_now - (uint32_t)((lag < C64_HZ ? lag : C64_HZ) * TICKS_PER_CYCLE_Q8 >> 8), r, v);
        } else sound_sid_queue(frame_t + ((cycles < 20000u ? cycles : 20000u) * TICKS_PER_CYCLE_Q8 >> 8), r, v);   // (its time in the frame; a long init's at most a frame on)
        return;
    }
    if (rt) {
        if ((a & 0xFF00) == 0xDC00) { cia_wr(&cia1, a & 15, v); if ((a & 15) == 4 || (a & 15) == 5) cia_timer = cia1.latch; return; }
        if ((a & 0xFF00) == 0xDD00 && (a & 15) >= 4) { cia_wr(&cia2, a & 15, v); return; }
        if (a == 0xD012) { ras_cmp = (uint16_t)((ras_cmp & 0x100) | v); return; }
        if (a == 0xD011) { ras_cmp = (uint16_t)((ras_cmp & 0xFF) | (v & 0x80) << 1); ram[a] = v; return; }
        if (a == 0xD01A) { vic_en = v & 15; return; }
        if (a == 0xD019) { vic_flags &= (uint8_t)~v; return; }
    }
    if (a == 0xDC04 || a == 0xDC05) { ram[a] = v; cia_timer = (uint16_t)(ram[0xDC04] | ram[0xDC05] << 8); return; }
    ram[a] = v;
}
static inline uint16_t rd16(uint16_t a) { return (uint16_t)(rd(a) | rd((uint16_t)(a + 1)) << 8); }
// an instruction's bytes: from RAM straight, but for code in pages 0-1 or under the I/O (rare)
static inline uint8_t fetch(uint16_t a) { return (a >= 0x200 && (a & 0xF000) != 0xD000) ? ram[a] : rd(a); }
static inline void push(uint8_t v) { zp[0x100 + c.s] = v; c.s--; }
static inline uint8_t pull(void) { c.s++; return zp[0x100 + c.s]; }

// ---------------------------------------------------------------- the 6502
static const uint8_t cyc[256] = {
    7,6,2,8,3,3,5,5,3,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,2,8,3,3,5,5,4,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,2,8,3,3,5,5,3,2,2,2,3,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    6,6,2,8,3,3,5,5,4,2,2,2,5,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,6,2,6,4,4,4,4,2,5,2,5,5,5,5,5,
    2,6,2,6,3,3,3,3,2,2,2,2,4,4,4,4, 2,5,2,5,4,4,4,4,2,4,2,4,4,4,4,4,
    2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7,
    2,6,2,8,3,3,5,5,2,2,2,2,4,4,6,6, 2,5,2,8,4,4,6,6,2,4,2,7,4,4,7,7 };

#define FC 0x01
#define FZ 0x02
#define FI 0x04
#define FD 0x08
#define FV 0x40
#define FN 0x80
static inline uint8_t nz(uint8_t v) { c.p = (uint8_t)((c.p & ~(FN | FZ)) | (v & FN) | (v ? 0 : FZ)); return v; }
static inline void setf(uint8_t f, bool on) { if (on) c.p |= f; else c.p &= (uint8_t)~f; }
static void adc(uint8_t v) {
    const unsigned cin = c.p & FC;
    if (c.p & FD) {
        unsigned lo = (c.a & 15u) + (v & 15u) + cin, hi = (unsigned)(c.a >> 4) + (v >> 4);
        if (lo > 9) { lo += 6; hi++; }
        setf(FV, (~(c.a ^ v) & (c.a ^ (hi << 4)) & 0x80) != 0);
        if (hi > 9) hi += 6;
        setf(FC, hi > 15);
        c.a = nz((uint8_t)(hi << 4 | (lo & 15)));
        return;
    }
    const unsigned r = c.a + v + cin;
    setf(FV, (~(c.a ^ v) & (c.a ^ r) & 0x80) != 0);
    setf(FC, r > 0xFF);
    c.a = nz((uint8_t)r);
}
static void sbc(uint8_t v) {
    if (c.p & FD) {
        const int cin = c.p & FC;
        int lo = (c.a & 15) - (v & 15) - (1 - cin), hi = (c.a >> 4) - (v >> 4);
        if (lo < 0) { lo -= 6; hi--; }
        if (hi < 0) hi -= 6;
        const int r = c.a - v - (1 - cin);
        setf(FV, ((c.a ^ v) & (c.a ^ r) & 0x80) != 0);
        setf(FC, r >= 0);
        c.a = nz((uint8_t)((hi << 4) | (lo & 15)));
        return;
    }
    adc((uint8_t)~v);
}
static inline void cmp(uint8_t r, uint8_t v) { setf(FC, r >= v); nz((uint8_t)(r - v)); }
static inline uint8_t asl(uint8_t v) { setf(FC, v & 0x80); return nz((uint8_t)(v << 1)); }
static inline uint8_t lsr(uint8_t v) { setf(FC, v & 1); return nz(v >> 1); }
static inline uint8_t rol(uint8_t v) { const uint8_t ci = c.p & FC; setf(FC, v & 0x80); return nz((uint8_t)(v << 1 | ci)); }
static inline uint8_t ror(uint8_t v) { const uint8_t ci = c.p & FC; setf(FC, v & 1); return nz((uint8_t)(v >> 1 | ci << 7)); }

// operand addresses (pc moved on past them)
#define A_IMM() (c.pc++)
#define A_ZP()  ((uint16_t)fetch(c.pc++))
#define A_ZPX() ((uint16_t)((fetch(c.pc++) + c.x) & 0xFF))
#define A_ZPY() ((uint16_t)((fetch(c.pc++) + c.y) & 0xFF))
static inline uint16_t a_abs(void) { const uint16_t a = (uint16_t)(fetch(c.pc) | fetch((uint16_t)(c.pc + 1)) << 8); c.pc = (uint16_t)(c.pc + 2); return a; }
#define A_ABS() a_abs()
#define A_ABX() ((uint16_t)(a_abs() + c.x))
#define A_ABY() ((uint16_t)(a_abs() + c.y))
static inline uint16_t a_izx(void) { const uint8_t z = (uint8_t)(fetch(c.pc++) + c.x); return (uint16_t)(zp[z] | zp[(uint8_t)(z + 1)] << 8); }
static inline uint16_t a_izy(void) { const uint8_t z = fetch(c.pc++); return (uint16_t)((zp[z] | zp[(uint8_t)(z + 1)] << 8) + c.y); }
#define A_IZX() a_izx()
#define A_IZY() a_izy()

// the address of op's operand for the 8 usual modes of its column (cc = op & 3, bbb = op >> 2 & 7)
static inline uint16_t mode_addr(uint8_t op) {
    switch ((op >> 2) & 7) {
    case 0: return (op & 1) ? A_IZX() : A_IMM();
    case 1: return A_ZP();
    case 2: return A_IMM();
    case 3: return A_ABS();
    case 4: return A_IZY();
    case 5: return ((op & 0xC2) == 0x82) ? A_ZPY() : A_ZPX();   // (LDX, STX, LAX, SAX: zp,Y)
    case 6: return A_ABY();
    default: return ((op & 0xC2) == 0x82) ? A_ABY() : A_ABX();   // (LDX, LAX: abs,Y)
    }
}

static inline void branch(bool cond) {
    const int8_t off = (int8_t)fetch(c.pc++);
    if (cond) { c.pc = (uint16_t)(c.pc + off); cycles++; }
}

// one instruction -> false: one it doesn't know (the tune stops)
static bool step(void) {
    const uint8_t op = fetch(c.pc++);
    cycles += cyc[op];
    uint16_t ad;
    uint8_t v;
    switch (op) {
    // ---- the ALU group (cc = 01): ORA AND EOR ADC STA LDA CMP SBC
    case 0x01: case 0x05: case 0x09: case 0x0D: case 0x11: case 0x15: case 0x19: case 0x1D: c.a = nz(c.a | rd(mode_addr(op))); break;
    case 0x21: case 0x25: case 0x29: case 0x2D: case 0x31: case 0x35: case 0x39: case 0x3D: c.a = nz(c.a & rd(mode_addr(op))); break;
    case 0x41: case 0x45: case 0x49: case 0x4D: case 0x51: case 0x55: case 0x59: case 0x5D: c.a = nz(c.a ^ rd(mode_addr(op))); break;
    case 0x61: case 0x65: case 0x69: case 0x6D: case 0x71: case 0x75: case 0x79: case 0x7D: adc(rd(mode_addr(op))); break;
    case 0x81: case 0x85: case 0x8D: case 0x91: case 0x95: case 0x99: case 0x9D: wr(mode_addr(op), c.a); break;
    case 0xA1: case 0xA5: case 0xA9: case 0xAD: case 0xB1: case 0xB5: case 0xB9: case 0xBD: c.a = nz(rd(mode_addr(op))); break;
    case 0xC1: case 0xC5: case 0xC9: case 0xCD: case 0xD1: case 0xD5: case 0xD9: case 0xDD: cmp(c.a, rd(mode_addr(op))); break;
    case 0xE1: case 0xE5: case 0xE9: case 0xED: case 0xF1: case 0xF5: case 0xF9: case 0xFD: case 0xEB: sbc(rd(mode_addr(op))); break;
    // ---- shifts and INC DEC (cc = 10)
    case 0x0A: c.a = asl(c.a); break;
    case 0x4A: c.a = lsr(c.a); break;
    case 0x2A: c.a = rol(c.a); break;
    case 0x6A: c.a = ror(c.a); break;
    case 0x06: case 0x0E: case 0x16: case 0x1E: ad = mode_addr(op); wr(ad, asl(rd(ad))); break;
    case 0x46: case 0x4E: case 0x56: case 0x5E: ad = mode_addr(op); wr(ad, lsr(rd(ad))); break;
    case 0x26: case 0x2E: case 0x36: case 0x3E: ad = mode_addr(op); wr(ad, rol(rd(ad))); break;
    case 0x66: case 0x6E: case 0x76: case 0x7E: ad = mode_addr(op); wr(ad, ror(rd(ad))); break;
    case 0xE6: case 0xEE: case 0xF6: case 0xFE: ad = mode_addr(op); wr(ad, nz((uint8_t)(rd(ad) + 1))); break;
    case 0xC6: case 0xCE: case 0xD6: case 0xDE: ad = mode_addr(op); wr(ad, nz((uint8_t)(rd(ad) - 1))); break;
    case 0xA2: case 0xA6: case 0xAE: case 0xB6: case 0xBE: c.x = nz(rd(op == 0xA2 ? A_IMM() : mode_addr(op))); break;
    case 0x86: case 0x8E: case 0x96: wr(mode_addr(op), c.x); break;
    // ---- cc = 00
    case 0xA0: c.y = nz(rd(A_IMM())); break;
    case 0xA4: case 0xAC: case 0xB4: case 0xBC: c.y = nz(rd(mode_addr(op))); break;
    case 0x84: case 0x8C: case 0x94: wr(mode_addr(op), c.y); break;
    case 0xC0: cmp(c.y, rd(A_IMM())); break;
    case 0xC4: case 0xCC: cmp(c.y, rd(mode_addr(op))); break;
    case 0xE0: cmp(c.x, rd(A_IMM())); break;
    case 0xE4: case 0xEC: cmp(c.x, rd(mode_addr(op))); break;
    case 0x24: case 0x2C: v = rd(mode_addr(op)); c.p = (uint8_t)((c.p & 0x3D) | (v & 0xC0) | ((c.a & v) ? 0 : FZ)); break;
    // ---- one-byte ones
    case 0xE8: c.x = nz((uint8_t)(c.x + 1)); break;
    case 0xCA: c.x = nz((uint8_t)(c.x - 1)); break;
    case 0xC8: c.y = nz((uint8_t)(c.y + 1)); break;
    case 0x88: c.y = nz((uint8_t)(c.y - 1)); break;
    case 0xAA: c.x = nz(c.a); break;
    case 0x8A: c.a = nz(c.x); break;
    case 0xA8: c.y = nz(c.a); break;
    case 0x98: c.a = nz(c.y); break;
    case 0xBA: c.x = nz(c.s); break;
    case 0x9A: c.s = c.x; break;
    case 0x48: push(c.a); break;
    case 0x68: c.a = nz(pull()); break;
    case 0x08: push(c.p | 0x30); break;
    case 0x28: c.p = (uint8_t)((pull() & 0xEF) | 0x20); break;
    case 0x18: c.p &= (uint8_t)~FC; break;
    case 0x38: c.p |= FC; break;
    case 0x58: c.p &= (uint8_t)~FI; break;
    case 0x78: c.p |= FI; break;
    case 0xB8: c.p &= (uint8_t)~FV; break;
    case 0xD8: c.p &= (uint8_t)~FD; break;
    case 0xF8: c.p |= FD; break;
    case 0xEA: case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: break;
    // ---- branches, jumps
    case 0x10: branch(!(c.p & FN)); break;
    case 0x30: branch(c.p & FN); break;
    case 0x50: branch(!(c.p & FV)); break;
    case 0x70: branch(c.p & FV); break;
    case 0x90: branch(!(c.p & FC)); break;
    case 0xB0: branch(c.p & FC); break;
    case 0xD0: branch(!(c.p & FZ)); break;
    case 0xF0: branch(c.p & FZ); break;
    case 0x4C: ad = a_abs(); idle_hit = ad == (uint16_t)(c.pc - 3); c.pc = ad; break;
    case 0x6C: ad = a_abs(); c.pc = (uint16_t)(rd(ad) | rd((uint16_t)((ad & 0xFF00) | ((ad + 1) & 0xFF))) << 8); break;   // (the 6502's page wrap)
    case 0x20: ad = a_abs(); push((uint8_t)((c.pc - 1) >> 8)); push((uint8_t)(c.pc - 1)); c.pc = ad; break;
    case 0x60: v = pull(); c.pc = (uint16_t)((pull() << 8 | v) + 1); break;
    case 0x40: c.p = (uint8_t)((pull() & 0xEF) | 0x20); v = pull(); c.pc = (uint16_t)(pull() << 8 | v); break;
    // ---- the undocumented ones players use
    case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: case 0x04: case 0x44: case 0x64:
    case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: c.pc++; break;                 // NOP with a byte
    case 0x0C: case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: c.pc = (uint16_t)(c.pc + 2); break;   // and two
    case 0xA3: case 0xA7: case 0xAF: case 0xB3: case 0xB7: case 0xBF: c.a = c.x = nz(rd(mode_addr(op))); break;   // LAX
    case 0x83: case 0x87: case 0x8F: case 0x97: wr(mode_addr(op), c.a & c.x); break;                  // SAX
    case 0xC3: case 0xC7: case 0xCF: case 0xD3: case 0xD7: case 0xDB: case 0xDF:                      // DCP
        ad = (op == 0xDB) ? A_ABY() : mode_addr(op); v = (uint8_t)(rd(ad) - 1); wr(ad, v); cmp(c.a, v); break;
    case 0xE3: case 0xE7: case 0xEF: case 0xF3: case 0xF7: case 0xFB: case 0xFF:                      // ISC
        ad = (op == 0xFB) ? A_ABY() : mode_addr(op); v = (uint8_t)(rd(ad) + 1); wr(ad, v); sbc(v); break;
    case 0x03: case 0x07: case 0x0F: case 0x13: case 0x17: case 0x1B: case 0x1F:                      // SLO
        ad = (op == 0x1B) ? A_ABY() : mode_addr(op); v = asl(rd(ad)); wr(ad, v); c.a = nz(c.a | v); break;
    case 0x23: case 0x27: case 0x2F: case 0x33: case 0x37: case 0x3B: case 0x3F:                      // RLA
        ad = (op == 0x3B) ? A_ABY() : mode_addr(op); v = rol(rd(ad)); wr(ad, v); c.a = nz(c.a & v); break;
    case 0x43: case 0x47: case 0x4F: case 0x53: case 0x57: case 0x5B: case 0x5F:                      // SRE
        ad = (op == 0x5B) ? A_ABY() : mode_addr(op); v = lsr(rd(ad)); wr(ad, v); c.a = nz(c.a ^ v); break;
    case 0x63: case 0x67: case 0x6F: case 0x73: case 0x77: case 0x7B: case 0x7F:                      // RRA
        ad = (op == 0x7B) ? A_ABY() : mode_addr(op); v = ror(rd(ad)); wr(ad, v); adc(v); break;
    case 0x0B: case 0x2B: c.a = nz(c.a & rd(A_IMM())); setf(FC, c.a & 0x80); break;                   // ANC
    case 0x4B: c.a = lsr(c.a & rd(A_IMM())); break;                                                   // ALR
    case 0x6B: c.a = ror(c.a & rd(A_IMM())); setf(FC, c.a & 0x40); setf(FV, ((c.a >> 6) ^ (c.a >> 5)) & 1); break;   // ARR
    case 0xCB: v = rd(A_IMM()); setf(FC, (c.a & c.x) >= v); c.x = nz((uint8_t)((c.a & c.x) - v)); break;   // SBX
    default: return false;                      // (JAM, the unstable ones, BRK: not in a tune)
    }
    return true;
}

// ---------------------------------------------------------------- calls
static void call(uint16_t addr, bool irq) {
    if (irq) {                                  // as the chip takes an interrupt: the return and the flags
        push((uint8_t)(SENTINEL >> 8)); push((uint8_t)SENTINEL); push(c.p & 0xEF);
        if (kernal_irq) { push(c.a); push(c.x); push(c.y); }   // (and what the KERNAL's handler keeps before $0314)
        c.p |= FI;
    } else {
        push((uint8_t)((SENTINEL - 1) >> 8)); push((uint8_t)(SENTINEL - 1));
    }
    c.pc = addr;
    cycles = 0;
    phase = 1;
}
static uint16_t irq_vector(void) {
    const uint16_t v = (uint16_t)(ram[0x314] | ram[0x315] << 8);
    kernal_irq = v != 0xEA31 && v != 0xEA81 && v != 0;
    return kernal_irq ? v : (uint16_t)(ram[0xFFFE] | ram[0xFFFF] << 8);
}

static void fail(uint8_t why);
static void cia_run(cia_t *t, uint32_t d) {
    if (!(t->cra & 1)) return;
    t->cnt -= (int32_t)d;
    if (t->cnt < 0) {                           // under: the flag, and from the latch again (or stopped: one-shot)
        const int32_t per = (int32_t)t->latch + 1;
        t->cnt += per * (1 + (-t->cnt - 1) / per);
        t->flags |= 1;
        if (t->cra & 8) t->cra &= (uint8_t)~1u;
    }
}
static void rt_tick(uint32_t d) {
    rt_cyc += d;
    ras_cyc = (uint16_t)(ras_cyc + d);
    while (ras_cyc >= RT_LINE) {                // the lines passed (a few at most, but for a wait skipped)
        ras_cyc = (uint16_t)(ras_cyc - RT_LINE);
        if (++ras_line == 312u) { ras_line = 0; frames++; }
        if (ras_line == ras_cmp) vic_flags |= 1;   // the raster line reached (the interrupt if enabled: vic_en)
    }
    cia_run(&cia1, d);
    cia_run(&cia2, d);
}
static void take_int(bool nmi) {                // the 6502 takes an interrupt (the KERNAL's way in when its ROM is in)
    push((uint8_t)(c.pc >> 8)); push((uint8_t)c.pc); push(c.p & 0xEF);
    c.p |= FI;
    if (zp[1] & 2) {                            // (the KERNAL's IRQ way in keeps A X Y; its NMI's, $FE43, only SEI: JMP ($0318))
        if (!nmi) { push(c.a); push(c.x); push(c.y); }
        c.pc = (uint16_t)(ram[nmi ? 0x318 : 0x314] | ram[nmi ? 0x319 : 0x315] << 8);
    }
    else c.pc = (uint16_t)(ram[nmi ? 0xFFFA : 0xFFFE] | ram[nmi ? 0xFFFB : 0xFFFF] << 8);
    cycles += 7;
}
static uint32_t rt_idle(void) {                 // cycles to the next thing that could end a wait
    uint32_t d = RT_FRAME;
    if ((cia1.cra & 1) && cia1.mask) d = (uint32_t)cia1.cnt + 1 < d ? (uint32_t)cia1.cnt + 1 : d;
    if ((cia2.cra & 1) && cia2.mask) d = (uint32_t)cia2.cnt + 1 < d ? (uint32_t)cia2.cnt + 1 : d;
    if (vic_en & 1) { const uint32_t at = ras_cmp * RT_LINE, now = ras_line * RT_LINE + ras_cyc; const uint32_t k = (at + RT_FRAME - now) % RT_FRAME; if (k && k < d) d = k; }
    return d;
}
static void rt_run(void) {
    const uint32_t el = rt_now - rt_last;       // the cycles due: the card's time since, at the C64's rate
    rt_last = rt_now;
    rt_rem += el % BUS_TICK_HZ * C64_HZ % BUS_TICK_HZ;
    rt_due += (uint64_t)el * C64_HZ / BUS_TICK_HZ + rt_rem / BUS_TICK_HZ;
    rt_rem %= BUS_TICK_HZ;
    if (rt_due > rt_cyc + C64_HZ / 10) rt_cyc = rt_due - C64_HZ / 50;   // (far behind, the flash written say: on from now)
    for (uint32_t n = 0; n < SLICE && rt_cyc < rt_due; n++) {
        const bool nmi = (cia2.flags & cia2.mask & 0x1F) != 0;
        if (nmi && !nmi_was) take_int(true);
        nmi_was = nmi;
        if (!(c.p & FI) && ((cia1.flags & cia1.mask & 0x1F) || (vic_flags & vic_en & 15))) take_int(false);
        if ((c.pc == 0xEA31 || c.pc == 0xEA81 || c.pc == 0xFEBC) && (zp[1] & 2)) {   // the KERNAL's way out
            c.y = pull(); c.x = pull(); c.a = pull();
            c.p = (uint8_t)((pull() & 0xEF) | 0x20); const uint8_t lo = pull(); c.pc = (uint16_t)(pull() << 8 | lo);
            rt_tick(20);
            continue;
        }
        if (c.pc == SENTINEL || idle_hit) {     // waiting (back from init, or a JMP to itself): on to the next event
            idle_hit = false;
            const uint32_t d = rt_idle(), left = (uint32_t)(rt_due - rt_cyc);
            rt_tick(d < left ? d : left);
            continue;
        }
        const uint32_t before = cycles;
        if (!step()) { fail(SIDTUNE_BAD_OP); return; }
        rt_tick(cycles - before);
    }
}

static void fail(uint8_t why) {
    err = why; state = SIDTUNE_FAILED; active = false; phase = 0;
}

void sidtune_poll(void) {
    if (quiet_req) { const uint8_t q = quiet_req; quiet_req = 0; sound_sid_queue(bus_now(), 31, 0); if (q == 2) sound_sid_queue(bus_now(), 30, 1); }
    if (!active) return;
    in_poll = true;
    __compiler_memory_barrier();
    if (!active) { in_poll = false; return; }
    const uint32_t now = bus_now();
    if (rt) {
        rt_now = now;
        rt_run();
        sidtune_ticks += bus_now() - now;
        in_poll = false;
        return;
    }
    if (phase == 2) {                           // between frames: the next due?
        if ((int32_t)(now - frame_t - period) < 0) { in_poll = false; return; }
        frame_t += period;
        if ((int32_t)(now - frame_t) > (int32_t)(BUS_TICK_HZ / 10)) frame_t = now;   // (far behind: from now)
        call(irq_play ? irq_vector() : play_addr, irq_play);
        call_left = PLAY_MAX;
        frames++;
    }
    for (uint32_t n = 0; n < SLICE && phase == 1; n++) {
        if (c.pc == SENTINEL || c.pc == 0xEA31 || c.pc == 0xEA81 || c.pc == 0xFEBC) {   // back (or into the KERNAL's interrupt end)
            if (c.pc != SENTINEL) { c.y = pull(); c.x = pull(); c.a = pull(); c.p = (uint8_t)((pull() & 0xEF) | 0x20); pull(); pull(); }
            phase = 2;
            if (!period) {                      // the init done: the rate, as it set it
                if (cia_timer > 255) period = (uint32_t)(((uint64_t)(cia_timer + 1u) * TICKS_PER_CYCLE_Q8) >> 8);
                else period = BUS_TICK_HZ * 10u / 501u;   // (50.1 Hz: the C64's PAL frame)
                if (period < BUS_TICK_HZ / 400u) period = BUS_TICK_HZ / 400u;
                rate_hz = (uint16_t)(BUS_TICK_HZ / period);
            }
            break;
        }
        if (!call_left--) { fail(SIDTUNE_STUCK); break; }
        if (!step()) { fail(SIDTUNE_BAD_OP); break; }
    }
    sidtune_ticks += bus_now() - now;
    in_poll = false;
}

void sidtune_stop(void) {
    active = false;
    __compiler_memory_barrier();
    while (in_poll) { }                         // (core 1 finishes its slice)
    phase = 0;
    if (state == SIDTUNE_PLAYING) state = SIDTUNE_STOPPED;
    quiet_req = 1;                              // the SID quiet (and back at 1 MHz)
}

static inline uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

int sidtune_start(const uint8_t *f, uint32_t len, int song) {
    sidtune_stop();
    if (len < 0x7C || (memcmp(f, "PSID", 4) && memcmp(f, "RSID", 4))) return SIDTUNE_NOT_SID;
    const bool rsid = f[0] == 'R';
    const uint16_t off = be16(f + 6), songs = be16(f + 0x0E), start = be16(f + 0x10);
    uint16_t load = be16(f + 8), init = be16(f + 0x0A);
    play_addr = be16(f + 0x0C);
    const uint32_t speed = (uint32_t)be16(f + 0x12) << 16 | be16(f + 0x14);
    if (off >= len) return SIDTUNE_NOT_SID;
    const uint8_t *body = f + off;
    uint32_t n = len - off;
    if (load == 0) { if (n < 2) return SIDTUNE_NOT_SID; load = (uint16_t)(body[0] | body[1] << 8); body += 2; n -= 2; }
    if ((uint32_t)load + n > 0x10000u) return SIDTUNE_TOO_BIG;
    if (!song) song = start ? start : 1;
    if (song < 1 || song > (songs ? songs : 1)) return SIDTUNE_BAD_SONG;
    if (!init) init = load;
    // the C64's memory: all 0, the tune at its address, the KERNAL's interrupt vector as the KERNAL leaves it
#if defined(UB_DEVICE) && UB_DEVICE
    // the cached window onto the PSRAM (the uncached one takes about half a microsecond a byte, and a tune's few
    // hot K of code and data are read over and over): every access to this 64K, core 0's here too, goes through it
    ram = (uint8_t *)PSRAM_BASE_ADDR + SIDTUNE_RAM;
#else
    ram = hal_card_memory() + SIDTUNE_RAM;
#endif
    memset(ram, 0, 0x10000);
    memset(zp, 0, sizeof zp);
    for (uint32_t i = 0; i < n; i++) { const uint32_t a = load + i; if (a < 0x200) zp[a] = body[i]; else ram[a] = body[i]; }
    zp[1] = 0x37;                               // (the processor port: the ROMs and I/O in, as at power-on)
    if (!(load <= 0x315 && load + n > 0x314)) { ram[0x314] = 0x31; ram[0x315] = 0xEA; }
    c.a = (uint8_t)(song - 1); c.x = c.y = 0; c.s = 0xFF; c.p = 0x24;
    cia_timer = 0; period = 0; frames = 0; rate_hz = 0;
    irq_play = rsid || play_addr == 0;
    rt = rsid;
    if (rt) {                                   // as the KERNAL leaves a C64: CIA 1's timer A at 60 Hz, its interrupt on
        memset(&cia1, 0, sizeof cia1); memset(&cia2, 0, sizeof cia2);
        cia1.latch = 0x4025; cia1.cnt = 0x4025; cia1.cra = 0x01; cia1.mask = 0x01;
        ras_cmp = 0; vic_en = 0; vic_flags = 0; nmi_was = false; ras_line = 0; ras_cyc = 0; idle_hit = false;
        rt_cyc = rt_due = 0; rt_rem = 0; rt_last = bus_now();
        c.p = 0x20;                             // (interrupts on: as after SYS)
        rate_hz = 50;                           // (for the seconds played: its frames)
    }
    const bool cia = rsid || ((speed >> ((song - 1) & 31)) & 1);
    if (!cia) cia_timer = 0;                    // (a VBI tune: 50 Hz, whatever timer its init sets)
    call(init, false);
    c.a = (uint8_t)(song - 1);
    call_left = INIT_MAX;
    frame_t = bus_now();
    err = 0;
    state = SIDTUNE_PLAYING;
    if (!cia) { period = BUS_TICK_HZ * 10u / 501u; rate_hz = 50; }
    quiet_req = 2;                              // (from a quiet SID, at the C64's clock: core 1 does it before the init's first write)
    __compiler_memory_barrier();
    active = true;
    return SIDTUNE_OK;
}

uint8_t sidtune_state(void) { return state; }
uint8_t sidtune_error(void) { return err; }
uint32_t sidtune_frames(void) { return frames; }
uint16_t sidtune_rate(void) { return rate_hz; }
