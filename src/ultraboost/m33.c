// m33.c - see m33.h
//
// Written from the Armv8-M Architecture Reference Manual (Arm DDI 0553), the Cortex-M33 Technical Reference Manual and the RP2350 data
// sheet. Each instruction is read once (decode) into ins_t and done from there. An IT instruction gives the up to four behind it
// their conditions as they are read: nothing may jump between them, so it is always the same.
//
// Time: an instruction takes the cycles of the M33's own table, and what is not in the 16 KB cache between the processor and the two
// serial memories takes the time the card's settings give those: the flash at a quarter of the clock, the PSRAM at a third.
#include "m33.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

m33_t m33;
typedef struct { uint8_t op, sub, cond, len, d, n, m, a, sh; uint32_t imm; } ins_t;     // (op is op | sub << 8: see OP)

static uint8_t *rmap[4096], *wmap[4096];
static ins_t *code, *fast; static uint32_t code_at, code_n, fast_at, fast_n;
static int32_t lim, left; static int stop; static int32_t cyc_now;

void m33_map(uint32_t at, uint8_t *p, bool write) { rmap[at >> 20] = p; wmap[at >> 20] = write ? p : 0; }
bool m33_code(uint32_t flash, uint32_t flash_n, uint32_t sram, uint32_t sram_n) {
    free(code); free(fast);
    code = calloc(flash_n / 2 + 4, sizeof *code); fast = calloc(sram_n / 2 + 4, sizeof *fast);
    code_at = flash; code_n = flash_n; fast_at = sram; fast_n = sram_n;
    return code && fast;
}
uint8_t *m33_mem(uint32_t at, uint32_t n, bool write) {
    uint8_t **const map = write ? wmap : rmap, *const p = map[at >> 20];
    if (!p || n > 0x1000000u || at + n < at) return 0;
    for (uint32_t k = at >> 20; n && k <= (at + n - 1u) >> 20; k++) if (map[k] != p + ((k - (at >> 20)) << 20)) return 0;   // (one piece in the PC's memory too)
    return p + (at & 0xFFFFFu);
}
static void halt(int why) { if (!stop) { stop = why; left = lim - cyc_now; } lim = INT32_MIN; }
void m33_pause(void) { halt(M33_PAUSED); }
int32_t m33_left(void) { return stop ? left : lim - cyc_now; }
static void fault(uint32_t at) { if (stop != M33_FAULT) { halt(M33_FAULT); stop = M33_FAULT; m33.why = at; } }

// ---------------------------------------------------------------- the cache before the serial memories: 2 ways of 1024 lines of 8 bytes
static uint32_t tag[1024][2]; static uint8_t older[1024]; static uint32_t flash_next;    // (a tag: the line << 1, b0: written to)
#define T_FLASH 120                         // 6 + 2 + 4 clocks of address, mode and waiting, 16 of data, 2 between two; 4 cycles each
#define T_NEXT   64                         // the line behind the last one: its data alone
#define T_PSRAM  97                         // 2 + 6 + 6 and 16, 3 cycles each, and 7 between two
static __attribute__((noinline)) void miss(uint32_t line, uint32_t *t, uint32_t w) {
    uint8_t *const o = &older[line & 1023u];
    uint32_t *const e = &t[*o];
    int32_t n;
    if (line < 0x11000000u >> 3) { n = line == flash_next ? T_NEXT : T_FLASH; flash_next = line + 1u; }
    else { n = T_PSRAM; flash_next = 0; }
    if (*e & 1u) { n += T_PSRAM; flash_next = 0; }
    *e = line << 1 | w; *o ^= 1;
    if (!stop) lim -= n;
}
static inline void cached(uint32_t a, uint32_t w) {
    const uint32_t line = a >> 3; uint32_t *const t = tag[line & 1023u];
    if (t[0] >> 1 == line) { t[0] |= w; older[line & 1023u] = 1; }
    else if (t[1] >> 1 == line) { t[1] |= w; older[line & 1023u] = 0; }
    else miss(line, t, w);
}
#define XIP(a) ((a) >> 25 == 0x10000000u >> 25)

static __attribute__((noinline)) uint32_t ld_io(uint32_t a, int32_t cyc) {
    uint32_t v = 0;
    cyc_now = cyc;
    if (!m33_io(a, &v)) { m33.at = a; fault(m33.r[15]); }
    return v;
}
static __attribute__((noinline)) void st_io(uint32_t a, int32_t cyc) { cyc_now = cyc; m33.at = a; fault(m33.r[15]); }
#define LD(name, type) static inline uint32_t name(uint32_t a, int32_t cyc) { \
    const uint8_t *const p = rmap[a >> 20]; type v; \
    if (__builtin_expect(!p, 0)) return ld_io(a, cyc); \
    if (XIP(a)) cached(a, 0); \
    memcpy(&v, p + (a & 0xFFFFFu), sizeof v); return (uint32_t)(int32_t)v; }
LD(ld32, uint32_t) LD(ld16, uint16_t) LD(ld8, uint8_t) LD(lds16, int16_t) LD(lds8, int8_t)
#define AGAIN 9                            // (code was written over: what was read of it is forgotten, and on)
static __attribute__((noinline)) void changed(int32_t cyc) { cyc_now = cyc; halt(AGAIN); }
static uint32_t hot_lo = 0xFFFFFFFFu, hot_hi;   // what was read of the SRAM
#define ST(name, type) static inline void name(uint32_t a, uint32_t v_, int32_t cyc) { \
    uint8_t *const p = wmap[a >> 20]; const type v = (type)v_; \
    if (__builtin_expect(!p, 0)) { st_io(a, cyc); return; } \
    if (XIP(a)) cached(a, 1); else if (__builtin_expect(a + 3u >= hot_lo && a < hot_hi, 0)) changed(cyc); \
    memcpy(p + (a & 0xFFFFFu), &v, sizeof v); }
ST(st32, uint32_t) ST(st16, uint16_t) ST(st8, uint8_t)

// ---------------------------------------------------------------- the operations
// Of those with an operand: _I a number, _R a register, _L one shifted left, _X any shift; then with flags: _IS, _RS, _XS
#define ALU(n) n##_I, n##_R, n##_L, n##_X, n##_IS, n##_RS, n##_XS
// A load or a store at: _I a register and a number, _R and a register, _P the sum kept (before), _Q (after)
#define MEM(n) n##_I, n##_R, n##_P, n##_Q
enum { NONE, NOP, UNDEF,
    ALU(AND), ALU(BIC), ALU(ORR), ALU(ORN), ALU(EOR), ALU(ADD), ALU(ADC), ALU(SBC), ALU(SUB), ALU(RSB), ALU(MOV), ALU(MVN),
    ALU(TST), ALU(TEQ), ALU(CMP), ALU(CMN),
    SHR, SHRS, MOVT,
    MEM(LDR), MEM(LDRB), MEM(LDRH), MEM(LDRSB), MEM(LDRSH), MEM(STR), MEM(STRB), MEM(STRH), LDRPC, LDRD, STRD, LDM, STM, STREX,
    B_, BL, BLX, BX, CBZ, CBNZ, TB, JMP, ADDPC,
    UBFX, SBFX, BFI, EXT, CLZ, RBIT, REV, REV16, REVSH,
    MUL, MULS, MLA, MLS, SMULL, UMULL, SMLAL, UMLAL, UMAAL, SDIV, UDIV, SMLAXY, SMLALXY, SMLAD, SMLALD, SMLAW, SMMLA, USADA8,
    SAT, SAT16, QADD, PKH, SEL, PAR, MRS, MSR,
    VLDR, VSTR, VLDM, VSTM, VMOVSR, VMOVRS, VMOV2R, VMOV2S, VMRS, VMSR, VMOVI, VFP, VONE, VCMP, VTOI, VTOF, VFIX, VSELM, VROUND, OPS };
_Static_assert(OPS < 256, "an operation is a byte");

static uint32_t ror(uint32_t v, unsigned n) { n &= 31u; return n ? v >> n | v << (32u - n) : v; }
// a shift by a number as the instruction has it (a right shift by 0 is by 32, a rotation by 0 is one through the carry)
static inline uint32_t shift(uint32_t v, unsigned type, unsigned n, uint32_t *c) {
    switch (type) {
    case 0: if (n) { *c = v >> (32u - n) & 1u; v <<= n; } return v;
    case 1: if (!n) { *c = v >> 31; return 0; } *c = v >> (n - 1u) & 1u; return v >> n;
    case 2: if (!n) { *c = v >> 31; return (uint32_t)((int32_t)v >> 31); } *c = v >> (n - 1u) & 1u; return (uint32_t)((int32_t)v >> n);
    default: if (!n) { const uint32_t o = *c; *c = v & 1u; return v >> 1 | o << 31; } *c = v >> (n - 1u) & 1u; return v >> n | v << (32u - n);
    }
}
// and by a register's low byte
static uint32_t shift_r(uint32_t v, unsigned type, unsigned n, uint32_t *c) {
    n &= 255u;
    if (!n) return v;
    if (type == 3) { v = ror(v, n); *c = v >> 31; return v; }
    if (n < 32) return shift(v, type, n, c);
    if (type == 2) { *c = v >> 31; return (uint32_t)((int32_t)v >> 31); }
    *c = n > 32 ? 0 : type ? v >> 31 : v & 1u;
    return 0;
}

// ---------------------------------------------------------------- reading the instructions
static uint32_t expand(uint32_t i12, uint8_t *c) {      // (Thumb's 12-bit numbers; c: the carry it gives, 2 none)
    const uint32_t b = i12 & 0xFFu;
    *c = 2;
    if (!(i12 >> 10)) switch (i12 >> 8 & 3u) { case 0: return b; case 1: return b << 16 | b; case 2: return b << 24 | b << 8; default: return b * 0x01010101u; }
    const uint32_t v = ror(0x80u | (i12 & 0x7Fu), i12 >> 7);
    *c = (uint8_t)(v >> 31);
    return v;
}
static int32_t sext(uint32_t v, int bits) { return (int32_t)(v << (32 - bits)) >> (32 - bits); }
enum { I, R, L, X, IS, RS, XS };
static void reg_shift(ins_t *i, int op, int s, unsigned type, unsigned n) {
    i->a = (uint8_t)n; i->sh = (uint8_t)type;
    i->op = (uint8_t)(op + (type == 0 && !n ? (s ? RS : R) : s ? XS : type == 0 ? L : X));
}

static void read16(ins_t *i, uint32_t pc, uint32_t h, bool it) {
    const int s = !it;
    const uint8_t d = h & 7u, n = h >> 3 & 7u, m = h >> 6 & 7u, t = h >> 8 & 7u;
    i->len = 2;
    switch (h >> 11) {
    case 0: case 1: case 2: i->d = d; i->m = n;
        if (!(h >> 6)) i->op = (uint8_t)(s ? MOV_RS : MOV_R); else reg_shift(i, MOV_I, s, h >> 11, h >> 6 & 31u);
        return;
    case 3: i->d = d; i->n = n; i->m = m; i->imm = m;
        i->op = (uint8_t)((h & 0x200u ? SUB_I : ADD_I) + (h & 0x400u ? (s ? IS : I) : (s ? RS : R)));
        return;
    case 4: i->d = t; i->imm = h & 255u; i->sh = 2; i->op = (uint8_t)(s ? MOV_IS : MOV_I); return;
    case 5: i->n = t; i->imm = h & 255u; i->op = CMP_IS; return;
    case 6: i->d = i->n = t; i->imm = h & 255u; i->op = (uint8_t)(s ? ADD_IS : ADD_I); return;
    case 7: i->d = i->n = t; i->imm = h & 255u; i->op = (uint8_t)(s ? SUB_IS : SUB_I); return;
    case 8:
        if (!(h & 0x400u)) {
            i->d = i->n = d; i->m = n;
            switch (h >> 6 & 15u) {
            case 0: i->op = (uint8_t)(s ? AND_RS : AND_R); return;
            case 1: i->op = (uint8_t)(s ? EOR_RS : EOR_R); return;
            case 2: case 3: case 4: case 7: { static const uint8_t k[8] = { 0, 0, 0, 1, 2, 0, 0, 3 }; i->sh = k[h >> 6 & 7u]; i->op = (uint8_t)(s ? SHRS : SHR); return; }
            case 5: i->op = (uint8_t)(s ? ADC_RS : ADC_R); return;
            case 6: i->op = (uint8_t)(s ? SBC_RS : SBC_R); return;
            case 8: i->op = TST_RS; return;
            case 9: i->n = n; i->imm = 0; i->op = (uint8_t)(s ? RSB_IS : RSB_I); return;
            case 10: i->op = CMP_RS; return;
            case 11: i->op = CMN_RS; return;
            case 12: i->op = (uint8_t)(s ? ORR_RS : ORR_R); return;
            case 13: i->op = (uint8_t)(s ? MULS : MUL); return;
            case 14: i->op = (uint8_t)(s ? BIC_RS : BIC_R); return;
            default: i->op = (uint8_t)(s ? MVN_RS : MVN_R); return;
            }
        }
        i->m = h >> 3 & 15u; i->d = (uint8_t)(d | (h >> 4 & 8u)); i->n = i->d;
        switch (h >> 8 & 3u) {
        case 0:
            if (i->m == 15) { i->imm = pc + 4u; i->op = ADD_I; if (i->d == 15) i->op = UNDEF; return; }
            if (i->d == 15) { i->imm = pc + 4u; i->op = ADDPC; return; }
            i->op = ADD_R; return;
        case 1: i->op = CMP_RS; return;
        case 2:
            if (i->m == 15) { i->imm = pc + 4u; i->op = i->d == 15 ? UNDEF : MOV_I; return; }
            i->op = i->d == 15 ? JMP : MOV_R; return;
        default: i->op = h & 0x80u ? BLX : BX; return;
        }
    case 9: i->d = t; i->n = 16; i->imm = ((pc + 4u) & ~3u) + (h & 255u) * 4u; i->op = LDR_I; return;
    case 10: case 11: { static const uint8_t k[8] = { STR_R, STRH_R, STRB_R, LDRSB_R, LDR_R, LDRH_R, LDRB_R, LDRSH_R }; i->d = d; i->n = n; i->m = m; i->a = 0; i->op = k[h >> 9 & 7u]; return; }
    case 12: case 13: i->d = d; i->n = n; i->imm = (h >> 6 & 31u) * 4u; i->op = h & 0x800u ? LDR_I : STR_I; return;
    case 14: case 15: i->d = d; i->n = n; i->imm = h >> 6 & 31u; i->op = h & 0x800u ? LDRB_I : STRB_I; return;
    case 16: case 17: i->d = d; i->n = n; i->imm = (h >> 6 & 31u) * 2u; i->op = h & 0x800u ? LDRH_I : STRH_I; return;
    case 18: case 19: i->d = t; i->n = 13; i->imm = (h & 255u) * 4u; i->op = h & 0x800u ? LDR_I : STR_I; return;
    case 20: i->d = t; i->imm = ((pc + 4u) & ~3u) + (h & 255u) * 4u; i->op = MOV_I; return;
    case 21: i->d = t; i->n = 13; i->imm = (h & 255u) * 4u; i->op = ADD_I; return;
    case 22: case 23:
        if ((h & 0xFF00u) == 0xB000u) { i->d = i->n = 13; i->imm = (h & 127u) * 4u; i->op = h & 0x80u ? SUB_I : ADD_I; return; }
        if ((h & 0xF500u) == 0xB100u) { i->n = d; i->imm = pc + 4u + ((h >> 3 & 31u) | (h >> 4 & 32u)) * 2u; i->op = h & 0x800u ? CBNZ : CBZ; return; }
        if ((h & 0xFF00u) == 0xB200u) {
            i->d = d; i->m = n; i->n = 16; i->sh = 0;
            switch (h >> 6 & 3u) { case 0: i->a = 0; break; case 1: i->a = 4; break; case 2: i->n = n; i->imm = 0xFFFFu; i->op = AND_I; return; default: i->n = n; i->imm = 0xFFu; i->op = AND_I; return; }
            i->op = EXT; return;
        }
        if ((h & 0xFE00u) == 0xB400u) { i->n = 13; i->imm = (h & 255u) | (h << 6 & 0x4000u); i->sh = 1; i->a = 1; i->op = STM; return; }
        if ((h & 0xFE00u) == 0xBC00u) { i->n = 13; i->imm = (h & 255u) | (h << 7 & 0x8000u); i->sh = 0; i->a = 1; i->op = LDM; return; }
        if ((h & 0xFF00u) == 0xBA00u && (h >> 6 & 3u) != 2) { static const uint8_t k[4] = { REV, REV16, 0, REVSH }; i->d = d; i->m = n; i->op = k[h >> 6 & 3u]; return; }
        if ((h & 0xFF00u) == 0xBF00u) { i->op = NOP; return; }      // (IT: see read)
        if ((h & 0xFFE8u) == 0xB660u) { i->op = NOP; return; }      // (interrupts on and off: it has none)
        break;
    case 24: case 25: i->n = t; i->imm = h & 255u; i->sh = 0; i->a = 1; i->op = h & 0x800u ? LDM : STM; if (h & 0x800u && i->imm >> t & 1u) i->a = 0; return;
    case 26: case 27:
        if ((h >> 8 & 15u) >= 14) break;
        i->cond = h >> 8 & 15u; i->imm = pc + 4u + (uint32_t)(sext(h & 255u, 8) * 2); i->op = B_; return;
    case 28: i->imm = pc + 4u + (uint32_t)(sext(h & 0x7FFu, 11) * 2); i->op = B_; return;
    }
    i->op = UNDEF;
}

// the operations with numbers and with shifted registers share their code; what is written to r15 is a test
static bool alu32(ins_t *i, unsigned op, int s, int *base) {
    static const uint8_t k[16] = { AND_I, BIC_I, ORR_I, ORN_I, EOR_I, 0, 0, 0, ADD_I, 0, ADC_I, SBC_I, 0, SUB_I, RSB_I, 0 };
    *base = k[op];
    if (!*base) return false;
    if (i->d == 15 && s) { if (op == 0) *base = TST_I; else if (op == 4) *base = TEQ_I; else if (op == 8) *base = CMN_I; else if (op == 13) *base = CMP_I; else return false; }
    else if (i->n == 15) { if (op == 2) *base = MOV_I; else if (op == 3) *base = MVN_I; else return false; }
    return true;
}
static void read_fp(ins_t *i, uint32_t h, uint32_t g) {
    const unsigned cp = g >> 8 & 15u, D = h >> 6 & 1u, N = g >> 7 & 1u, M = g >> 5 & 1u, vn = h & 15u, vd = g >> 12, vm = g & 15u;
    i->op = UNDEF;
    if (cp != 10 && cp != 11) return;
    const uint8_t sd = (uint8_t)(vd << 1 | D), sn = (uint8_t)(vn << 1 | N), sm = (uint8_t)(vm << 1 | M);
    if ((h & 0xFE00u) == 0xEC00u) {
        const unsigned P = h >> 8 & 1u, U = h >> 7 & 1u, W = h >> 5 & 1u, load = h >> 4 & 1u;
        if (!P && !U && !W) {                       // two registers each way
            if (!D) return;
            i->n = (uint8_t)vd; i->m = (uint8_t)vn; i->d = cp == 11 ? (uint8_t)((M << 4 | vm) * 2u) : sm;
            if (i->d > 30) return;
            i->op = load ? VMOV2R : VMOV2S; return;
        }
        i->n = (uint8_t)vn; i->d = cp == 11 ? (uint8_t)((D << 4 | vd) * 2u) : sd;
        i->a = cp == 11 ? (uint8_t)(g & 0xFEu) : (uint8_t)(g & 0xFFu);
        if (P && !W) {
            const uint32_t o = (g & 255u) * 4u;
            i->a = cp == 11 ? 2 : 1;
            i->imm = U ? o : 0u - o;
            if (vn == 15) return;                   // (a number beside the code: see read32, which knows where)
            if (i->d + i->a > 32) return;
            i->op = load ? VLDR : VSTR; return;
        }
        if (i->d + i->a > 32 || vn == 15) return;
        i->sh = (uint8_t)(P | W << 1); i->imm = (g & 255u) * 4u;
        i->op = load ? VLDM : VSTM; return;
    }
    if (g & 0x10u) {
        if ((h & 0xFF00u) != 0xEE00u) return;
        i->n = (uint8_t)vd;                         // (Rt)
        if (cp == 10 && !(h & 0xE0u)) { i->d = sn; i->op = h & 0x10u ? VMOVRS : VMOVSR; return; }
        if (cp == 11 && !(h & 0xC0u) && !(g & 0x60u)) { const unsigned s = (N << 4 | vn) * 2u + (h >> 5 & 1u); if (s > 31) return; i->d = (uint8_t)s; i->op = h & 0x10u ? VMOVRS : VMOVSR; return; }
        if (cp == 10 && (h & 0xEFu) == 0xE1u) { i->op = h & 0x10u ? VMRS : VMSR; return; }
        return;
    }
    if (cp != 10) return;
    i->d = sd; i->n = sn; i->m = sm;
    const unsigned op = g >> 6 & 1u, k = h >> 4 & 11u;
    if ((h & 0xFF00u) == 0xFE00u) {
        if (k < 4) { if (op) return; i->a = (uint8_t)k; i->sh = 0; i->op = VSELM; return; }
        if (k == 8) { i->a = (uint8_t)op; i->sh = 1; i->op = VSELM; return; }
        if (k == 11 && op && (h & 15u) >= 8 && (h & 15u) < 12 && !N) { i->a = h & 3u; i->op = VROUND; return; }
        if (k == 11 && op && (h & 15u) >= 12) { i->a = h & 3u; i->sh = (uint8_t)N; i->op = VTOI; return; }      // (a: to the nearest away, even, up, down)
        return;
    }
    if ((h & 0xFF00u) != 0xEE00u) return;
    if (k != 11) {                                  // (a: 0 mla 1 mls 2 nmls 3 nmla 4 mul 5 nmul 6 add 7 sub 8 div 10 fnms 11 fnma 12 fma 13 fms)
        if (k == 8 && op) return;
        i->a = (uint8_t)((k < 4 ? k * 2u : k == 8 ? 8u : k == 9 ? 10u : 12u) + op); i->op = VFP; return;
    }
    if (!op) {
        const uint32_t b = vn << 4 | vm;
        i->imm = (b & 0x80u) << 24 | (b & 0x40u ? 0x3E000000u : 0x40000000u) | (b & 0x3Fu) << 19; i->op = VMOVI; return;
    }
    switch (vn) {
    case 0: case 1: i->a = (uint8_t)(vn << 1 | N); i->op = VONE; return;        // (mov, abs, neg, sqrt)
    case 4: i->a = 0; i->op = VCMP; return;
    case 5: i->a = 1; i->op = VCMP; return;
    case 6: i->a = N ? 4 : 1; i->op = VROUND; return;
    case 7: i->a = 1; i->op = VROUND; return;
    case 8: i->a = (uint8_t)N; i->op = VTOF; return;
    case 12: case 13: i->a = N ? 4 : 1; i->sh = vn & 1u; i->op = VTOI; return;  // (sh: with a sign. Without N: as the FPSCR says, which is to the nearest even)
    case 10: case 11: case 14: case 15: {
        const int size = N ? 32 : 16, f = size - (int)(vm << 1 | M);
        if (f < 0) return;
        i->a = (uint8_t)f; i->sh = (uint8_t)((vn >> 2 & 1u) | (vn & 1u) << 1 | N << 2); i->op = VFIX; return;   // (b0 to fixed, b1 unsigned, b2 32 bits)
    }
    }
}
static void read32(ins_t *i, uint32_t pc, uint32_t h, uint32_t g) {
    const uint8_t n = h & 15u, d = g >> 8 & 15u, t = (uint8_t)(g >> 12), m = g & 15u;
    const int s = h >> 4 & 1u;
    int base;
    i->len = 4; i->d = d; i->n = n; i->m = m; i->op = UNDEF;
    if ((h & 0xEC00u) == 0xEC00u) {                 // the coprocessors: 10 and 11, floating point
        read_fp(i, h, g);
        if (i->op == UNDEF && (h & 0xFF2Fu) == 0xED0Fu && (g & 0xE00u) == 0xA00u) {
            i->n = 16; i->imm = ((pc + 4u) & ~3u) + i->imm;
            if (i->d + i->a <= 32) i->op = h & 0x10u ? VLDR : UNDEF;
        }
        return;
    }
    switch (h >> 9 & 15u) {                         // (b12-9)
    case 4:                                         // E8, E9
        if (!(h & 0x40u)) {                         // several registers
            const unsigned k = h >> 7 & 3u;
            if (k != 1 && k != 2) return;
            i->imm = g; i->sh = k == 2; i->a = h >> 5 & 1u; i->op = s ? LDM : STM;
            if (s && g >> n & 1u) i->a = 0;
            return;
        }
        if (h & 0x120u) {                           // two
            const uint32_t o = (g & 255u) * 4u;
            i->d = t; i->m = d; i->imm = h & 0x80u ? o : 0u - o; i->sh = (uint8_t)((h >> 8 & 1u) | (h >> 4 & 2u));
            if (n == 15) { i->n = 16; i->imm += (pc + 4u) & ~3u; i->sh = 1; }
            i->op = s ? LDRD : STRD; return;
        }
        i->d = t;
        if (!(h & 0x80u)) { i->imm = (g & 255u) * 4u; if (s) i->op = LDR_I; else { i->m = d; i->a = 2; i->op = STREX; } return; }
        i->imm = 0;
        switch (g >> 4 & 15u) {
        case 0: case 1: if (!s) return; i->m = m; i->sh = g >> 4 & 1u; if (n == 15) { i->n = 16; i->imm = pc + 4u; } i->a = i->d = 0; i->op = TB; return;
        case 4: case 12: if (s) i->op = LDRB_I; else { i->m = m; i->a = 0; i->op = STREX; } return;
        case 5: case 13: if (s) i->op = LDRH_I; else { i->m = m; i->a = 1; i->op = STREX; } return;
        case 14: if (s) i->op = LDR_I; else { i->m = m; i->a = 2; i->op = STREX; } return;
        case 8: i->op = s ? LDRB_I : STRB_I; return;
        case 9: i->op = s ? LDRH_I : STRH_I; return;
        case 10: i->op = s ? LDR_I : STR_I; return;
        default: return;
        }
        return;
    case 5: {                                       // EA, EB: a shifted register
        const unsigned op = h >> 5 & 15u, sn = (g >> 10 & 28u) | (g >> 6 & 3u), type = g >> 4 & 3u;
        if (op == 6) { i->a = (uint8_t)sn; i->sh = type >> 1; i->op = PKH; return; }
        if (alu32(i, op, s, &base)) reg_shift(i, base, s, type, sn);
        return;
    }
    case 8: case 9: case 10: case 11: {             // F0 - F7
        if (g & 0x8000u) {
            if (g & 0x1000u) {                      // B, BL: 25 bits
                const uint32_t S = h >> 10 & 1u, j1 = g >> 13 & 1u, j2 = g >> 11 & 1u;
                i->imm = pc + 4u + (uint32_t)sext(S << 24 | (~(j1 ^ S) & 1u) << 23 | (~(j2 ^ S) & 1u) << 22 | (h & 0x3FFu) << 12 | (g & 0x7FFu) << 1, 25);
                i->op = g & 0x4000u ? BL : B_; return;
            }
            if (g & 0x4000u) return;
            if ((h >> 6 & 14u) != 14u) {
                i->cond = h >> 6 & 15u;
                i->imm = pc + 4u + (uint32_t)sext((h >> 10 & 1u) << 20 | (g >> 11 & 1u) << 19 | (g >> 13 & 1u) << 18 | (h & 63u) << 12 | (g & 0x7FFu) << 1, 21);
                i->op = B_; return;
            }
            if ((h & 0xFFE0u) == 0xF3A0u) { i->op = NOP; return; }      // hints and barriers
            if ((h & 0xFFE0u) == 0xF380u) { i->imm = g & 255u; i->a = g >> 10 & 3u; i->op = MSR; return; }
            if ((h & 0xFFE0u) == 0xF3E0u) { i->imm = g & 255u; i->op = MRS; return; }
            return;
        }
        const uint32_t i12 = (h >> 10 & 1u) << 11 | (g >> 4 & 0x700u) | (g & 255u);
        if (!(h & 0x200u)) { if (alu32(i, h >> 5 & 15u, s, &base)) { i->imm = expand(i12, &i->sh); i->op = (uint8_t)(base + (s ? IS : I)); } return; }
        const unsigned lsb = (g >> 10 & 28u) | (g >> 6 & 3u);
        switch (h >> 4 & 31u) {
        case 0: case 10:
            i->imm = i12; i->op = h & 0x80u ? SUB_I : ADD_I;
            if (n == 15) { const uint32_t p = (pc + 4u) & ~3u; i->imm = h & 0x80u ? p - i12 : p + i12; i->op = MOV_I; }
            return;
        case 4: i->imm = (uint32_t)n << 12 | i12; i->op = MOV_I; return;
        case 12: i->imm = (uint32_t)n << 12 | i12; i->op = MOVT; return;
        case 16: case 18: case 24: case 26:         // (imm: the shift; sh: b0 right, b1 unsigned)
            i->sh = (uint8_t)((h >> 5 & 1u) | (h >> 6 & 2u));
            if (h & 0x20u && !lsb) { i->a = (uint8_t)((g & 15u) + !(i->sh & 2u)); i->op = SAT16; return; }
            i->a = (uint8_t)((g & 31u) + !(i->sh & 2u)); i->imm = lsb; i->op = SAT; return;
        case 20: i->a = (uint8_t)lsb; i->sh = (uint8_t)(31u - (g & 31u)); i->op = SBFX; if (lsb + (g & 31u) > 31) i->op = UNDEF; return;
        case 28: i->a = (uint8_t)lsb; i->imm = 0xFFFFFFFFu >> (31u - (g & 31u)); i->op = UBFX; return;
        case 22: if ((g & 31u) < lsb) return; i->a = (uint8_t)lsb; i->imm = (0xFFFFFFFFu >> (31u - ((g & 31u) - lsb))) << lsb; if (n == 15) i->n = 16; i->op = BFI; return;
        }
        return;
    }
    case 12: {                                      // F8, F9: one register
        static const uint8_t k[2][4] = { { STRB_I, STRH_I, STR_I, 0 }, { LDRB_I, LDRH_I, LDR_I, 0 } };
        const unsigned size = h >> 5 & 3u, sign = h >> 8 & 1u;
        unsigned op = k[s][size];
        if (!op || (sign && (!s || size == 2))) return;
        if (sign) op = size ? LDRSH_I : LDRSB_I;
        i->d = t;
        if (t == 15 && size != 2) { i->op = s ? NOP : UNDEF; return; }          // (only a hint)
        unsigned mode = 0;                          // (_I _R _P _Q)
        if (n == 15) { if (!s) return; i->n = 16; i->imm = ((pc + 4u) & ~3u) + (h & 0x80u ? g & 0xFFFu : 0u - (g & 0xFFFu)); }
        else if (h & 0x80u) i->imm = g & 0xFFFu;
        else if (g & 0x800u) {
            const uint32_t o = g & 255u;
            i->imm = g & 0x200u ? o : 0u - o;
            mode = !(g & 0x400u) ? 3 : g & 0x100u ? 2 : 0;
            if (mode == 3 && !(g & 0x100u)) return;
        } else if (!(g & 0xFC0u)) { mode = 1; i->a = g >> 4 & 3u; }
        else return;
        i->op = (uint8_t)(op + mode);
        if (t == 15) { if (!s) { i->op = UNDEF; return; } i->sh = (uint8_t)mode; i->op = LDRPC; }
        return;
    }
    case 13:                                        // FA, FB
        if (!(h & 0x100u)) {
            if ((g & 0xF000u) != 0xF000u) return;
            if (!(h & 0x80u)) {
                if (!(g & 0xF0u)) { i->sh = h >> 5 & 3u; i->op = s ? SHRS : SHR; return; }
                if (!(g & 0x80u) || (h & 0x70u) > 0x50u) return;
                i->a = h >> 4 & 7u; i->sh = (g >> 4 & 3u) * 8u; if (n == 15) i->n = 16; i->op = EXT; return;    // (a: sxth uxth sxtb16 uxtb16 sxtb uxtb)
            }
            if (!(g & 0x80u)) { i->a = h >> 4 & 7u; i->sh = g >> 4 & 7u; i->op = PAR; if ((i->a == 3 || i->a == 7) || (i->sh & 3u) == 3) i->op = UNDEF; return; }
            if (g & 0x40u) return;
            i->a = g >> 4 & 3u;
            switch (h >> 4 & 7u) {
            case 0: i->op = QADD; return;
            case 1: { static const uint8_t k[4] = { REV, REV16, RBIT, REVSH }; i->op = k[i->a]; return; }
            case 2: if (!i->a) i->op = SEL; return;
            case 3: if (!i->a) i->op = CLZ; return;
            }
            return;
        }
        i->a = t; i->sh = g >> 4 & 15u;
        if (!(h & 0x80u)) {
            if (t == 15) i->a = 16;                 // (nothing added)
            switch (h >> 4 & 7u) {
            case 0: if (i->sh == 0) i->op = t == 15 ? MUL : MLA; else if (i->sh == 1) { i->a = t; i->op = MLS; } return;
            case 1: if (i->sh < 4) i->op = SMLAXY; return;
            case 2: case 4: if (i->sh < 2) { if (h & 0x40u) i->sh |= 2; i->op = SMLAD; } return;
            case 3: if (i->sh < 2) i->op = SMLAW; return;
            case 5: case 6: if (i->sh < 2) { if (h & 0x20u) i->sh |= 2; i->op = SMMLA; } return;
            case 7: if (!i->sh) i->op = USADA8; return;
            }
            return;
        }
        switch (h >> 4 & 7u) {                      // (d the high half, a the low one)
        case 0: if (!i->sh) i->op = SMULL; return;
        case 1: if (i->sh == 15) i->op = SDIV; return;
        case 2: if (!i->sh) i->op = UMULL; return;
        case 3: if (i->sh == 15) i->op = UDIV; return;
        case 4: if (!i->sh) i->op = SMLAL; else if (i->sh >> 2 == 2) { i->sh &= 3; i->op = SMLALXY; } else if (i->sh >> 1 == 6) { i->sh &= 1; i->op = SMLALD; } return;
        case 5: if (i->sh >> 1 == 6) { i->sh = (i->sh & 1) | 2; i->op = SMLALD; } return;
        case 6: if (!i->sh) i->op = UMLAL; else if (i->sh == 6) i->op = UMAAL; return;
        }
        return;
    }
}
static inline uint32_t half(uint32_t a) { const uint8_t *const p = rmap[a >> 20]; uint16_t v = 0xDE00u; if (p) memcpy(&v, p + (a & 0xFFFFFu), 2); return v; }
static ins_t one[8]; static uint32_t one_at[8];
static ins_t *slot(uint32_t pc) {
    if (pc - code_at < code_n) return &code[(pc - code_at) >> 1];
    if (pc - fast_at < fast_n) { if (pc < hot_lo) hot_lo = pc; if (pc + 4u > hot_hi) hot_hi = pc + 4u; return &fast[(pc - fast_at) >> 1]; }
    const uint32_t k = pc >> 1 & 7u;                // (elsewhere: the last eight)
    if (one_at[k] != pc) { one_at[k] = pc; memset(&one[k], 0, sizeof one[0]); }
    return &one[k];
}
static void read_at(uint32_t pc, ins_t *i, uint8_t cond, bool it) {
    const uint32_t h = half(pc);
    memset(i, 0, sizeof *i);
    i->cond = cond;
    if (!rmap[pc >> 20]) { i->op = UNDEF; i->len = 2; return; }
    if (h >> 11 >= 29) read32(i, pc, h, half(pc + 2u)); else read16(i, pc, h, it);
}
static __attribute__((noinline)) ins_t *read(uint32_t pc) {
    ins_t *const i = slot(pc);
    read_at(pc, i, 14, false);
    const uint32_t h = half(pc);
    if ((h & 0xFF00u) == 0xBF00u && h & 15u) {      // IT: its instructions' conditions, a bit each after the first
        uint32_t mask = h & 15u, at = pc + 2u;
        const unsigned c = h >> 4 & 15u;
        for (unsigned bit = c & 1u;; ) {
            ins_t *const k = slot(at);
            read_at(at, k, (uint8_t)((c & 14u) | bit), true);
            at += k->len;
            bit = mask >> 3 & 1u; mask = mask << 1 & 15u;
            if (!mask) break;
        }
    }
    return i;
}

// ---------------------------------------------------------------- what is not done often, by itself
static uint32_t sat(int64_t v, int bits, bool sign) {
    const int64_t hi = sign ? ((int64_t)1 << (bits - 1)) - 1 : ((int64_t)1 << bits) - 1, lo = sign ? -((int64_t)1 << (bits - 1)) : 0;
    if (v > hi) { m33.q = 1; return (uint32_t)hi; }
    if (v < lo) { m33.q = 1; return (uint32_t)lo; }
    return (uint32_t)v;
}
static int32_t part(uint32_t v, unsigned top) { return (int16_t)(top ? v >> 16 : v); }
static uint32_t add_q(uint32_t a, int64_t b) { const int64_t v = (int64_t)(int32_t)a + b; if (v != (int32_t)v) m33.q = 1; return (uint32_t)v; }
static uint32_t parallel(uint32_t a, uint32_t b, unsigned op, unsigned how) {     // op: add8 add16 asx - sub8 sub16 sax; how: b2 unsigned, 0 plain 1 saturated 2 halved
    const bool un = how & 4u, bytes = op == 0 || op == 4;
    uint32_t out = 0, ge = 0;
    const int n = bytes ? 4 : 2, w = bytes ? 8 : 16;
    for (int k = 0; k < n; k++) {
        const int j = op == 2 || op == 6 ? 1 - k : k;       // (crossed)
        const uint32_t mask = bytes ? 0xFFu : 0xFFFFu;
        const uint32_t ua = a >> k * w & mask, ub = b >> j * w & mask;
        const int32_t x = un ? (int32_t)ua : sext(ua, w), y = un ? (int32_t)ub : sext(ub, w);
        const bool minus = op == 4 || op == 5 || (op == 2 && !k) || (op == 6 && k);
        int32_t v = minus ? x - y : x + y;
        if ((how & 3u) == 0) { const bool g = un && !minus ? v > (int32_t)mask : v >= 0; if (g) ge |= bytes ? 1u << k : 3u << 2 * k; }
        else if ((how & 3u) == 1) { const int32_t hi = un ? (int32_t)mask : (int32_t)(mask >> 1), lo = un ? 0 : -hi - 1; v = v > hi ? hi : v < lo ? lo : v; }
        else v >>= 1;
        out |= ((uint32_t)v & mask) << k * w;
    }
    if ((how & 3u) == 0) m33.ge = ge;
    return out;
}
static inline float f_(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static inline uint32_t u_(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
static uint32_t canon(float f) { return f != f ? 0x7FC00000u | (u_(f) & 0x803FFFFFu) : u_(f); }
static float rounded(float f, unsigned how) {       // 0 to the nearest, halves away; 1 halves to the even one; 2 up; 3 down; 4 to 0
    switch (how) { case 0: return roundf(f); case 2: return ceilf(f); case 3: return floorf(f); case 4: return truncf(f);
    default: { const float r = roundf(f); return fabsf(r - f) == .5f ? 2.f * roundf(f / 2.f) : r; } }
}
static uint32_t to_int(float f, unsigned how, bool sign) {
    if (f != f) return 0;
    const float r = rounded(f, how);
    if (sign) return r >= 2147483648.f ? 0x7FFFFFFFu : r < -2147483648.f ? 0x80000000u : (uint32_t)(int32_t)r;
    return r >= 4294967296.f ? 0xFFFFFFFFu : r <= 0 ? 0 : (uint32_t)r;
}
static uint32_t vfp(unsigned k, uint32_t d, uint32_t n, uint32_t m) {
    const float a = f_(n), b = f_(m), c = f_(d);
    float p = a * b;                                // (on its own: CMakeLists keeps the compiler from making one of two)
    switch (k) {
    case 0: return canon(c + p);
    case 1: return canon(c - p);
    case 2: return canon(p - c);
    case 3: return canon(-c - p);
    case 4: return canon(p);
    case 5: return canon(-p);
    case 6: return canon(a + b);
    case 7: return canon(a - b);
    case 8: return canon(a / b);
    case 10: return canon(fmaf(a, b, -c));
    case 11: return canon(fmaf(-a, b, -c));
    case 12: return canon(fmaf(a, b, c));
    default: return canon(fmaf(-a, b, c));
    }
}
static uint32_t flags(void) { return (m33.nz & 0x80000000u) | (uint32_t)(m33.nz == 0) << 30 | m33.c << 29 | m33.v << 28 | m33.q << 27 | m33.ge << 16; }
static void set_flags(uint32_t v) { m33.nz = v & 0x80000000u ? 0x80000000u : !(v >> 30 & 1u); m33.c = v >> 29 & 1u; m33.v = v >> 28 & 1u; }
static inline bool holds(unsigned cond, uint32_t nz, uint32_t c, uint32_t v) {
    bool t;
    switch (cond >> 1) {
    case 0: t = nz == 0; break;
    case 1: t = c; break;
    case 2: t = nz >> 31; break;
    case 3: t = v; break;
    case 4: t = c && nz; break;
    case 5: t = nz >> 31 == v; break;
    case 6: t = nz && nz >> 31 == v; break;
    default: return true;
    }
    return t != (cond & 1u);
}
static int bits(uint32_t v) { int n = 0; for (; v; v &= v - 1u) n++; return n; }

static void forget(void) {
    if (fast) memset(fast, 0, (fast_n / 2 + 4) * sizeof *fast);
    memset(one, 0, sizeof one); memset(one_at, 0xFF, sizeof one_at);
    hot_lo = 0xFFFFFFFFu; hot_hi = 0;
}
void m33_reset(void) {
    memset(&m33, 0, sizeof m33); m33.nz = 1;
    for (int i = 0; i < 1024; i++) tag[i][0] = tag[i][1] = 0xFFFFFFFEu;
    memset(older, 0, sizeof older); flash_next = 0;
    if (code) memset(code, 0, (code_n / 2 + 4) * sizeof *code);
    forget();
}

// ---------------------------------------------------------------- doing them
int m33_run(int32_t cycles, int32_t *took) {
    uint32_t *const r = m33.r, *const s = m33.s;
    uint32_t pc = r[15] & ~1u, nz = m33.nz, C = m33.c, V = m33.v, line = 0xFFFFFFFFu;
    int32_t cyc = 0;
    stop = 0; lim = cycles; left = 0;
again:
    while (cyc < lim) {
        ins_t *i;
        if (pc - code_at < code_n) {
            i = &code[(pc - code_at) >> 1];
            if (pc >> 3 != line) { line = pc >> 3; cached(pc, 0); }
        } else if (pc - fast_at < fast_n) i = &fast[(pc - fast_at) >> 1];
        else if (pc < 0x100000u) {                  // the card's services
            r[15] = r[14]; cyc_now = cyc;
            m33_host(pc);
            pc = r[15] & ~1u; line = 0xFFFFFFFFu; cyc += 20;
            continue;
        } else i = slot(pc);
        if (__builtin_expect(!i->op, 0)) i = read(pc);
        cyc++;
        if (i->cond != 14 && !holds(i->cond, nz, C, V)) { pc += i->len; continue; }
        r[15] = pc;                                 // (for a fault; nothing reads it: see read16)
        pc += i->len;
#define D r[i->d]
#define N r[i->n]
#define M r[i->m]
#define WRITE(v) D = (v)
#define NOWRITE(v) (void)(v)
#define LOGIC(name, keep, expr) \
        case name##_I: { const uint32_t o = i->imm, a = N; (void)a; keep(expr); break; } \
        case name##_R: { const uint32_t o = M, a = N; (void)a; keep(expr); break; } \
        case name##_L: { const uint32_t o = M << i->a, a = N; (void)a; keep(expr); break; } \
        case name##_X: { uint32_t k = C; const uint32_t o = shift(M, i->sh, i->a, &k), a = N; (void)a; keep(expr); break; } \
        case name##_IS: { const uint32_t o = i->imm, a = N; (void)a; nz = (expr); if (i->sh < 2) C = i->sh; keep(nz); break; } \
        case name##_RS: { const uint32_t o = M, a = N; (void)a; nz = (expr); keep(nz); break; } \
        case name##_XS: { const uint32_t o = shift(M, i->sh, i->a, &C), a = N; (void)a; nz = (expr); keep(nz); break; }
#define SUM(x, y, cin, keep) { const uint32_t p = (x), q = (y); const uint64_t t = (uint64_t)p + q + (cin); nz = (uint32_t)t; C = (uint32_t)(t >> 32); V = ((p ^ nz) & (q ^ nz)) >> 31; keep(nz); }
#define ARITH(name, keep, x, y, cin) \
        case name##_I: { const uint32_t o = i->imm, a = N; keep((x) + (y) + (cin)); break; } \
        case name##_R: { const uint32_t o = M, a = N; keep((x) + (y) + (cin)); break; } \
        case name##_L: { const uint32_t o = M << i->a, a = N; keep((x) + (y) + (cin)); break; } \
        case name##_X: { uint32_t k = C; const uint32_t o = shift(M, i->sh, i->a, &k), a = N; keep((x) + (y) + (cin)); break; } \
        case name##_IS: { const uint32_t o = i->imm, a = N; SUM(x, y, cin, keep) break; } \
        case name##_RS: { const uint32_t o = M, a = N; SUM(x, y, cin, keep) break; } \
        case name##_XS: { uint32_t k = C; const uint32_t o = shift(M, i->sh, i->a, &k), a = N; SUM(x, y, cin, keep) break; }
#define LOADS(name, f) \
        case name##_I: D = f(N + i->imm, cyc); cyc++; break; \
        case name##_R: D = f(N + (M << i->a), cyc); cyc++; break; \
        case name##_P: { const uint32_t a = N + i->imm, v = f(a, cyc); N = a; D = v; cyc++; break; } \
        case name##_Q: { const uint32_t a = N, v = f(a, cyc); N = a + i->imm; D = v; cyc++; break; }
#define STORES(name, f) \
        case name##_I: f(N + i->imm, D, cyc); break; \
        case name##_R: f(N + (M << i->a), D, cyc); break; \
        case name##_P: { const uint32_t a = N + i->imm; f(a, D, cyc); N = a; break; } \
        case name##_Q: { const uint32_t a = N; f(a, D, cyc); N = a + i->imm; break; }
#define GO(to) do { pc = (to) & ~1u; cyc += 2; } while (0)
        switch (i->op) {
        case NOP: break;
        LOGIC(AND, WRITE, a & o) LOGIC(BIC, WRITE, a & ~o) LOGIC(ORR, WRITE, a | o) LOGIC(ORN, WRITE, a | ~o) LOGIC(EOR, WRITE, a ^ o)
        LOGIC(MOV, WRITE, o) LOGIC(MVN, WRITE, ~o) LOGIC(TST, NOWRITE, a & o) LOGIC(TEQ, NOWRITE, a ^ o)
        ARITH(ADD, WRITE, a, o, 0u) ARITH(ADC, WRITE, a, o, C) ARITH(SUB, WRITE, a, ~o, 1u) ARITH(SBC, WRITE, a, ~o, C) ARITH(RSB, WRITE, ~a, o, 1u)
        ARITH(CMP, NOWRITE, a, ~o, 1u) ARITH(CMN, NOWRITE, a, o, 0u)
        case SHR: { uint32_t k = C; D = shift_r(N, i->sh, M, &k); break; }
        case SHRS: nz = D = shift_r(N, i->sh, M, &C); break;
        case MOVT: D = (D & 0xFFFFu) | i->imm << 16; break;
        LOADS(LDR, ld32) LOADS(LDRB, ld8) LOADS(LDRH, ld16) LOADS(LDRSB, lds8) LOADS(LDRSH, lds16)
        STORES(STR, st32) STORES(STRB, st8) STORES(STRH, st16)
        case LDRPC: {
            uint32_t a = N;
            if (i->sh == 1) a += M << i->a; else if (i->sh != 3) a += i->imm;
            const uint32_t v = ld32(a, cyc);
            if (i->sh == 2) N = a; else if (i->sh == 3) N = a + i->imm;
            GO(v); cyc++; break;
        }
        case LDRD: case STRD: {
            const uint32_t b = N, a = i->sh & 1u ? b + i->imm : b;
            if (i->op == LDRD) { const uint32_t v = ld32(a, cyc), w = ld32(a + 4u, cyc); if (i->sh & 2u) N = b + i->imm; D = v; M = w; cyc += 2; }
            else { st32(a, D, cyc); st32(a + 4u, M, cyc); if (i->sh & 2u) N = b + i->imm; cyc++; }
            break;
        }
        case LDM: {
            const int n = bits(i->imm); uint32_t a = i->sh ? N - 4u * (uint32_t)n : N; const uint32_t end = i->sh ? a : a + 4u * (uint32_t)n;
            const uint32_t list = i->imm; const uint8_t base = i->n, back = i->a;
            for (uint32_t k = list & 0x7FFFu; k; k &= k - 1u, a += 4u) r[__builtin_ctz(k)] = ld32(a, cyc);
            if (back) r[base] = end;
            cyc += n;
            if (list & 0x8000u) GO(ld32(a, cyc));
            break;
        }
        case STM: {
            const int n = bits(i->imm); uint32_t a = i->sh ? N - 4u * (uint32_t)n : N; const uint32_t end = i->sh ? a : a + 4u * (uint32_t)n;
            for (uint32_t k = i->imm & 0x7FFFu; k; k &= k - 1u, a += 4u) st32(a, r[__builtin_ctz(k)], cyc);
            if (i->a) N = end;
            cyc += n - 1;
            break;
        }
        case STREX: { const uint32_t a = N + i->imm, v = D; if (i->a == 2) st32(a, v, cyc); else if (i->a) st16(a, v, cyc); else st8(a, v, cyc); M = 0; break; }
        case B_: GO(i->imm); break;
        case BL: r[14] = pc | 1u; GO(i->imm); break;
        case BLX: { const uint32_t a = M; r[14] = pc | 1u; GO(a); break; }
        case BX: case JMP: GO(M); break;
        case ADDPC: GO(M + i->imm); break;
        case CBZ: if (!N) GO(i->imm); break;
        case CBNZ: if (N) GO(i->imm); break;
        case TB: { const uint32_t b = N + i->imm; GO(pc + 2u * (i->sh ? ld16(b + M * 2u, cyc) : ld8(b + M, cyc))); cyc++; break; }
        case UBFX: D = N >> i->a & i->imm; break;
        case SBFX: { const unsigned up = i->sh - i->a; D = (uint32_t)((int32_t)(N << up) >> i->sh); break; }
        case BFI: D = (D & ~i->imm) | (N << i->a & i->imm); break;
        case EXT: {
            const uint32_t v = ror(M, i->sh), a = N;
            switch (i->a) {
            case 0: D = a + (uint32_t)(int16_t)v; break;
            case 1: D = a + (uint16_t)v; break;
            case 2: D = ((a + (uint32_t)(int8_t)v) & 0xFFFFu) | ((a >> 16) + (uint32_t)(int8_t)(v >> 16)) << 16; break;
            case 3: D = ((a + (v & 0xFFu)) & 0xFFFFu) | ((a >> 16) + (v >> 16 & 0xFFu)) << 16; break;
            case 4: D = a + (uint32_t)(int8_t)v; break;
            default: D = a + (uint8_t)v; break;
            }
            break;
        }
        case CLZ: D = M ? (uint32_t)__builtin_clz(M) : 32u; break;
        case RBIT: { uint32_t v = M; v = (v >> 1 & 0x55555555u) | (v & 0x55555555u) << 1; v = (v >> 2 & 0x33333333u) | (v & 0x33333333u) << 2; v = (v >> 4 & 0x0F0F0F0Fu) | (v & 0x0F0F0F0Fu) << 4; D = __builtin_bswap32(v); break; }
        case REV: D = __builtin_bswap32(M); break;
        case REV16: { const uint32_t v = M; D = (v >> 8 & 0x00FF00FFu) | (v & 0x00FF00FFu) << 8; break; }
        case REVSH: { const uint32_t v = M; D = (uint32_t)(int32_t)(int16_t)(uint16_t)((v >> 8 & 0xFFu) | (v & 0xFFu) << 8); break; }
        case MUL: D = N * M; break;
        case MULS: nz = D = N * M; break;
        case MLA: D = r[i->a] + N * M; break;
        case MLS: D = r[i->a] - N * M; break;
        case SMULL: { const int64_t v = (int64_t)(int32_t)N * (int32_t)M; r[i->a] = (uint32_t)v; D = (uint32_t)((uint64_t)v >> 32); break; }
        case UMULL: { const uint64_t v = (uint64_t)N * M; r[i->a] = (uint32_t)v; D = (uint32_t)(v >> 32); break; }
        case SMLAL: { const uint64_t v = ((uint64_t)D << 32 | r[i->a]) + (uint64_t)((int64_t)(int32_t)N * (int32_t)M); r[i->a] = (uint32_t)v; D = (uint32_t)(v >> 32); break; }
        case UMLAL: { const uint64_t v = ((uint64_t)D << 32 | r[i->a]) + (uint64_t)N * M; r[i->a] = (uint32_t)v; D = (uint32_t)(v >> 32); break; }
        case UMAAL: { const uint64_t v = (uint64_t)N * M + D + r[i->a]; r[i->a] = (uint32_t)v; D = (uint32_t)(v >> 32); break; }
        case SDIV: { const int32_t a = (int32_t)N, b = (int32_t)M; D = !b ? 0 : b == -1 ? 0u - (uint32_t)a : (uint32_t)(a / b); cyc += 5; break; }
        case UDIV: { const uint32_t b = M; D = b ? N / b : 0; cyc += 5; break; }
        case SMLAXY: { const uint32_t a = r[i->a]; D = i->a == 16 ? (uint32_t)(part(N, i->sh & 2u) * part(M, i->sh & 1u)) : add_q(a, (int64_t)part(N, i->sh & 2u) * part(M, i->sh & 1u)); break; }
        case SMLALXY: { const uint64_t v = ((uint64_t)D << 32 | r[i->a]) + (uint64_t)(int64_t)(part(N, i->sh & 2u) * part(M, i->sh & 1u)); r[i->a] = (uint32_t)v; D = (uint32_t)(v >> 32); break; }
        case SMLAD: case SMLALD: {
            const uint32_t n = N, m = i->sh & 1u ? ror(M, 16) : M;
            const int64_t x = (int64_t)part(n, 0) * part(m, 0), y = (int64_t)part(n, 1) * part(m, 1), v = i->sh & 2u ? x - y : x + y;
            if (i->op == SMLAD) D = add_q(r[i->a], v);
            else { const uint64_t w = ((uint64_t)D << 32 | r[i->a]) + (uint64_t)v; r[i->a] = (uint32_t)w; D = (uint32_t)(w >> 32); }
            break;
        }
        case SMLAW: D = add_q(r[i->a], (int64_t)(int32_t)N * part(M, i->sh & 1u) >> 16); break;
        case SMMLA: { const uint64_t p = (uint64_t)((int64_t)(int32_t)N * (int32_t)M), a = (uint64_t)r[i->a] << 32; D = (uint32_t)(((i->sh & 2u ? a - p : a + p) + (i->sh & 1u ? 0x80000000u : 0u)) >> 32); break; }
        case USADA8: { uint32_t v = r[i->a]; for (int k = 0; k < 32; k += 8) { const int q = (int)(N >> k & 255u) - (int)(M >> k & 255u); v += (uint32_t)(q < 0 ? -q : q); } D = v; break; }
        case SAT: { const int32_t v = i->sh & 1u ? (int32_t)N >> i->imm : (int32_t)(N << i->imm); D = sat(v, i->a, !(i->sh & 2u)); break; }
        case SAT16: { const uint32_t v = N; D = (sat(part(v, 0), i->a, !(i->sh & 2u)) & 0xFFFFu) | sat(part(v, 1), i->a, !(i->sh & 2u)) << 16; break; }
        case QADD: { int64_t n = (int32_t)N; if (i->a & 1u) n = (int32_t)sat(2 * n, 32, true); D = sat(i->a & 2u ? (int32_t)M - n : (int32_t)M + n, 32, true); break; }     // (Rm and then Rn)
        case PKH: { uint32_t k = C; const uint32_t o = shift(M, i->sh ? 2 : 0, i->a, &k); D = i->sh ? (N & 0xFFFF0000u) | (o & 0xFFFFu) : (o & 0xFFFF0000u) | (N & 0xFFFFu); break; }
        case SEL: { uint32_t k = 0; for (int b = 0; b < 4; b++) if (m33.ge >> b & 1u) k |= 0xFFu << 8 * b; D = (N & k) | (M & ~k); break; }
        case PAR: D = parallel(N, M, i->a, i->sh); break;
        case MRS: m33.nz = nz; m33.c = C; m33.v = V; D = i->imm < 4 ? flags() : i->imm == 8 || i->imm == 9 ? r[13] : 0; break;
        case MSR: if (i->imm < 4) { const uint32_t v = N; if (i->a & 2u) { set_flags(v); m33.q = v >> 27 & 1u; nz = m33.nz; C = m33.c; V = m33.v; } if (i->a & 1u) m33.ge = v >> 16 & 15u; } break;
        case VLDR: { const uint32_t a = N + i->imm; s[i->d] = ld32(a, cyc); if (i->a == 2) s[i->d + 1] = ld32(a + 4u, cyc); cyc += i->a; break; }
        case VSTR: { const uint32_t a = N + i->imm; st32(a, s[i->d], cyc); if (i->a == 2) st32(a + 4u, s[i->d + 1], cyc); cyc += i->a - 1; break; }
        case VLDM: case VSTM: {
            uint32_t a = i->sh & 1u ? N - i->imm : N;
            if (i->sh & 2u) N = i->sh & 1u ? a : a + i->imm;
            for (int k = 0; k < i->a; k++, a += 4u) if (i->op == VLDM) s[i->d + k] = ld32(a, cyc); else st32(a, s[i->d + k], cyc);
            cyc += i->a; break;
        }
        case VMOVSR: s[i->d] = N; break;
        case VMOVRS: N = s[i->d]; break;
        case VMOV2R: N = s[i->d]; M = s[i->d + 1]; break;
        case VMOV2S: s[i->d] = N; s[i->d + 1] = M; break;
        case VMRS: if (i->n == 15) { set_flags(m33.fpscr); nz = m33.nz; C = m33.c; V = m33.v; } else N = m33.fpscr; break;
        case VMSR: m33.fpscr = N; break;
        case VMOVI: s[i->d] = i->imm; break;
        case VFP: s[i->d] = vfp(i->a, s[i->d], s[i->n], s[i->m]); if (i->a == 8) cyc += 13; else if (i->a > 9 || i->a < 4) cyc += 2; break;
        case VONE: { const uint32_t v = s[i->m]; s[i->d] = i->a == 0 ? v : i->a == 1 ? v & 0x7FFFFFFFu : i->a == 2 ? v ^ 0x80000000u : canon(sqrtf(f_(v))); if (i->a == 3) cyc += 13; break; }
        case VCMP: {
            const float a = f_(s[i->d]), b = i->a ? 0.f : f_(s[i->m]);
            m33.fpscr = (m33.fpscr & 0x0FFFFFFFu) | (a == b ? 0x60000000u : a < b ? 0x80000000u : a > b ? 0x20000000u : 0x30000000u);
            break;
        }
        case VTOI: s[i->d] = to_int(f_(s[i->m]), i->a, i->sh); break;
        case VTOF: s[i->d] = u_(i->a ? (float)(int32_t)s[i->m] : (float)s[i->m]); break;
        case VFIX: {
            const float unit = ldexpf(1.f, i->a); const bool un = i->sh & 2u, w = i->sh & 4u; const uint32_t v = s[i->d];
            if (i->sh & 1u) { const uint32_t o = to_int(f_(v) * unit, 4, !un); s[i->d] = w ? o : un ? (o > 0xFFFFu ? 0xFFFFu : o) : (uint32_t)((int32_t)o > 32767 ? 32767 : (int32_t)o < -32768 ? -32768 : (int32_t)o); }
            else s[i->d] = u_((w ? un ? (float)v : (float)(int32_t)v : un ? (float)(uint16_t)v : (float)(int16_t)v) / unit);
            break;
        }
        case VSELM: {
            const uint32_t n = s[i->n], m = s[i->m];
            if (!i->sh) { static const uint8_t k[4] = { 0, 6, 10, 12 }; s[i->d] = holds(k[i->a], nz, C, V) ? n : m; }
            else { const float a = f_(n), b = f_(m); s[i->d] = a != a ? canon(b) : b != b ? n : a == b ? (i->a ? n | m : n & m) : (i->a ? a < b : a > b) ? n : m; }
            break;
        }
        case VROUND: s[i->d] = canon(copysignf(rounded(f_(s[i->m]), i->a), f_(s[i->m]))); break;
        default: pc = r[15]; cyc_now = cyc; m33.at = pc; fault(pc); break;
        }
    }
    if (stop == AGAIN) { forget(); stop = 0; lim = cyc + left; goto again; }
    r[15] = pc; r[16] = 0; m33.nz = nz; m33.c = C; m33.v = V;
    *took = cycles - (stop ? left : lim - cyc);
    return stop;
}
