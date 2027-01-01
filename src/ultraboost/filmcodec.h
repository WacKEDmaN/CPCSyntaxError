// filmcodec.h - the picture coding of .UBF films: what the card (film.c), the emulator and the converter
// (cpc/symbos/makefilm.c) share, so that all three make the same dots.
//
// Written for this card: a film that a CPC can carry, 25-40 KB a second. A picture is Y at full size, U and V at half of it
// each way, in squares of 16 x 16. A square is as it was (skip), moved from the picture before (one vector, or one for each
// 8 x 8; quarter dots, straight-line interpolation), or made from its neighbours; then 8 x 8 cosine transforms of what is
// left. All of it in an adaptive binary range coder (the kind LZMA uses). After it the 8 x 8 edges are smoothed.
//
// A file (all numbers little endian):
//   0 "UBFILM1",0   8 width, 10 height (2 bytes each, multiples of 16)   12 pictures in 100 seconds (2)
//   14 shape: width / height x 1000 as it is to be seen (2)   16 pictures (4)   20 sound samples a second, 0 none (2)
//   22 channels (1)   23 0   24 how many key pictures (4)   28 where their list is in the file (4)   32 where the pictures start (4)
//   36 the longest packet (4)   40 bytes a second it was made for (4)   44 its name (20)
// then packets, one for each picture: length of what follows (3), b0 a key picture, b1 nothing changed (1); sound bytes (2);
// the sound of that picture's time (for each channel: predictor 2, step 1, 0, then IMA ADPCM, low 4 bits first);
// the picture: q (1), then the range coder's bytes. The list: for each key picture its number (4) and its place in the file (4).
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#ifndef FC_FN
#define FC_FN                            // where its functions and its tables go (film_hot_e.c: the SymbOS engine's place)
#define FC_DATA
#endif
#define FC_MAGIC "UBFILM1"
#define FC_HEAD 64u
#define FC_MAXDOTS 87040u               // (1.5 bytes a dot in 128K, with a little over)
#define FC_KEY 1
#define FC_SAME 2

typedef struct { int16_t x, y; } fc_mv_t;
enum { FB_INTRA = 1, FB_NZ = 2, FB_SKIP = 4, FB_U = 8, FB_V = 16 };     // a block's flags (SKIP, U, V: its square's, in all four)

#define FC_SIG  0                       // [4 kinds][64]: this coefficient is not 0
#define FC_LAST 256                     // [4][64]: and it is the last
#define FC_GT   512                     // [4][5 x 3]: levels over 1, 2, more
#define FC_SKIP 572
#define FC_INTRA 575
#define FC_SPLIT 578
#define FC_MODE 579                     // [2][3]
#define FC_CBP  585                     // [3][3]
#define FC_MVD  594                     // [2][12]
#define FC_NCTX 618

typedef struct fc_s {
    // the range decoder: bytes at in[pos & mask], left of them
    const uint8_t *in; uint32_t pos, mask, left, range, code;
    uint16_t ctx[FC_NCTX];
    uint16_t w, h, mbw, mbh;
    uint8_t *cur, *ref;                 // Y, then U, then V
    // the row of squares being made: its dots' place (at least 2 rows of dots before it, for fc_smooth), and the last row of
    // dots before it as it was before fc_smooth. In cur itself (fc_row), or a strip in faster memory (film.c)
    uint8_t *py, *pu, *pv; const uint8_t *uy, *uu, *uv;
    uint8_t *flag; fc_mv_t *mv;         // for each 8 x 8 of the picture
    uint8_t q; bool key;
} fc_t;

#include "filmcodec_init.h"             // fc_ctx0: where the probabilities start

static const uint8_t fc_zig[64] FC_DATA = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };
// a step of the levels: x 2 each 6 q (16 is a step of 1 of the transform's units, which are 8 x the dots')
static const uint16_t fc_step6[6] FC_DATA = { 64, 72, 81, 91, 102, 114 };
static inline int fc_step(int q, int at) {  // (coarser for the fine detail)
    const int s = (fc_step6[q % 6] << (q / 6)) >> 3;
    return (s * (16 + (at & 7) + (at >> 3)) + 8) >> 4;
}
static inline int fc_clip(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
#if defined(__ARM_FEATURE_DSP)
static inline uint8_t fc_u8(int v) { uint32_t r; __asm("usat %0, #8, %1" : "=r"(r) : "r"(v) : "cc"); return (uint8_t)r; }
#else
static inline uint8_t fc_u8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
#endif
static inline uint32_t fc_rd4(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline void fc_wr4(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

// ---------------------------------------------------------------- the range decoder
static inline uint32_t fc_byte(fc_t *f) { if (!f->left) return 0; f->left--; return f->in[f->pos++ & f->mask]; }
static inline int fc_bit(fc_t *f, unsigned c) {
    const uint32_t p = f->ctx[c], bound = (f->range >> 11) * p;
    int b;
    if (f->code < bound) { f->range = bound; f->ctx[c] = (uint16_t)(p + ((2048 - p) >> 5)); b = 0; }
    else { f->code -= bound; f->range -= bound; f->ctx[c] = (uint16_t)(p - (p >> 5)); b = 1; }
    if (f->range < 1u << 24) { f->range <<= 8; f->code = f->code << 8 | fc_byte(f); }
    return b;
}
static inline int fc_raw(fc_t *f) {     // a bit with no odds
    f->range >>= 1;
    const int b = f->code >= f->range;
    if (b) f->code -= f->range;
    if (f->range < 1u << 24) { f->range <<= 8; f->code = f->code << 8 | fc_byte(f); }
    return b;
}
static FC_FN int fc_eg(fc_t *f, int k) {      // Exp-Golomb of raw bits
    int v = 0;
    while (k < 16 && fc_raw(f)) v += 1 << k++;
    while (k--) v += fc_raw(f) << k;
    return v;
}

// ---------------------------------------------------------------- the transform back: c (8 x the dots' units, spoiled) added to d
#define FC_C(x) ((int)((x) * 4096 + .5))
static inline void fc_idct1(int *o, int i0, int i1, int i2, int i3, int i4, int i5, int i6, int i7) {
    const int z1 = (i2 + i6) * FC_C(0.541196100), t2 = z1 - i6 * FC_C(1.847759065), t3 = z1 + i2 * FC_C(0.765366865);
    const int t0 = (i0 + i4) << 12, t1 = (i0 - i4) << 12;
    const int e0 = t0 + t3, e3 = t0 - t3, e1 = t1 + t2, e2 = t1 - t2;
    const int a = i7 + i1, b = i5 + i3, c = i7 + i3, d = i5 + i1, z5 = (c + d) * FC_C(1.175875602);
    const int za = -a * FC_C(0.899976223), zb = -b * FC_C(2.562915447), zc = z5 - c * FC_C(1.961570560), zd = z5 - d * FC_C(0.390180644);
    const int o0 = i7 * FC_C(0.298631336) + za + zc, o1 = i5 * FC_C(2.053119869) + zb + zd;
    const int o2 = i3 * FC_C(3.072711026) + zb + zc, o3 = i1 * FC_C(1.501321110) + za + zd;
    o[0] = e0 + o3; o[7] = e0 - o3; o[1] = e1 + o2; o[6] = e1 - o2; o[2] = e2 + o1; o[5] = e2 - o1; o[3] = e3 + o0; o[4] = e3 - o0;
}
static FC_FN void fc_idct_add(int16_t *c, uint8_t *d, int stride, int last) {
    if (last == 0) {                    // only the mean
        const int v = (c[0] + 32) >> 6;
        for (int y = 0; y < 8; y++, d += stride) for (int x = 0; x < 8; x++) d[x] = fc_u8(d[x] + v);
        return;
    }
    int o[8];
    for (int x = 0; x < 8; x++) {
        int16_t *const p = c + x;
        if (!(p[8] | p[16] | p[24] | p[32] | p[40] | p[48] | p[56])) { const int16_t v = p[0]; for (int y = 0; y < 64; y += 8) p[y] = v; continue; }
        fc_idct1(o, p[0], p[8], p[16], p[24], p[32], p[40], p[48], p[56]);
        for (int y = 0; y < 8; y++) p[y * 8] = (int16_t)((o[y] + (1 << 11)) >> 12);
    }
    for (int y = 0; y < 8; y++, c += 8, d += stride) {
        fc_idct1(o, c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]);
        for (int x = 0; x < 8; x++) d[x] = fc_u8(d[x] + ((o[x] + (1 << 17)) >> 18));
    }
}

// ---------------------------------------------------------------- where the dots come from
// n x n dots of s, fx and fy eighths of a dot further
static FC_FN void fc_move(uint8_t *d, const uint8_t *s, int stride, int n, unsigned fx, unsigned fy) {
    if (!(fx | fy)) {
        for (int y = 0; y < n; y++, d += stride, s += stride) for (int x = 0; x < n; x += 4) fc_wr4(d + x, fc_rd4(s + x));
        return;
    }
    const uint32_t a = (8 - fx) * (8 - fy), b = fx * (8 - fy), c = (8 - fx) * fy, e = fx * fy, M = 0x00FF00FFu, R = 0x00200020u;
    for (int y = 0; y < n; y++, d += stride, s += stride)
        for (int x = 0; x < n; x += 4) {            // (two dots in a word each time: no sum is over 16 bits)
            const uint32_t p = fc_rd4(s + x);
            uint32_t lo = (p & M) * a + R, hi = (p >> 8 & M) * a + R;
            if (b) { const uint32_t v = fc_rd4(s + x + 1); lo += (v & M) * b; hi += (v >> 8 & M) * b; }
            if (c) { const uint32_t v = fc_rd4(s + x + stride); lo += (v & M) * c; hi += (v >> 8 & M) * c; }
            if (e) { const uint32_t v = fc_rd4(s + x + stride + 1); lo += (v & M) * e; hi += (v >> 8 & M) * e; }
            fc_wr4(d + x, (lo >> 6 & M) | (hi << 2 & 0xFF00FF00u));
        }
}
// a square of n (16 or 8) dots at x, y moved by v: Y and both colours, to dy, du, dv
static FC_FN void fc_predict(const fc_t *f, uint8_t *dy, uint8_t *du, uint8_t *dv, int x, int y, int n, fc_mv_t v) {
    const int w = f->w, cw = w / 2, luma = w * f->h, cs = cw * (f->h / 2);
    const int at = (y + (v.y >> 2)) * w + x + (v.x >> 2);
    fc_move(dy, f->ref + at, w, n, (unsigned)(v.x & 3) * 2, (unsigned)(v.y & 3) * 2);
    const int ct = (y / 2 + (v.y >> 3)) * cw + x / 2 + (v.x >> 3);
    fc_move(du, f->ref + luma + ct, cw, n / 2, v.x & 7, v.y & 7);
    fc_move(dv, f->ref + luma + cs + ct, cw, n / 2, v.x & 7, v.y & 7);
}
// kept inside the picture (whatever the file says)
static inline fc_mv_t fc_inside(const fc_t *f, int x, int y, int n, int vx, int vy) {
    return (fc_mv_t){ (int16_t)fc_clip(vx, -x * 4, (f->w - n - x) * 4), (int16_t)fc_clip(vy, -y * 4, (f->h - n - y) * 4) };
}
// from its neighbours: an 8 x 8 at d; mode 0 their mean, 1 from above, 2 from the left, 3 both slopes
static FC_FN void fc_intra(uint8_t *d, int s, const uint8_t *u, int mode, bool up, bool left) {     // u: the dots above
    if (mode == 1 && !up) mode = 0;
    if (mode == 2 && !left) mode = 0;
    if (mode == 3 && !(up && left)) mode = 0;
    if (mode == 0) {
        int v = 0, n = 0;
        if (up) { for (int i = 0; i < 8; i++) v += u[i]; n += 8; }
        if (left) { for (int i = 0; i < 8; i++) v += d[i * s - 1]; n += 8; }
        v = n ? (v + n / 2) / n : 128;
        for (int y = 0; y < 8; y++) memset(d + y * s, v, 8);
    } else if (mode == 1) { for (int y = 0; y < 8; y++) memcpy(d + y * s, u, 8); }
    else if (mode == 2) { for (int y = 0; y < 8; y++) memset(d + y * s, d[y * s - 1], 8); }
    else { const int c = u[-1]; for (int y = 0; y < 8; y++) { const int k = d[y * s - 1] - c; for (int x = 0; x < 8; x++) d[y * s + x] = fc_u8(u[x] + k); } }
}
static inline int fc_med(int a, int b, int c) { return a > b ? b > c ? b : a > c ? c : a : a > c ? a : b > c ? c : b; }
// what the vector of the 8 x 8 block (or square: n 2) at bx, by most likely is
static FC_FN fc_mv_t fc_guess(const fc_t *f, int bx, int by, int n) {
    const int s = f->mbw * 2;
    const fc_mv_t z = { 0, 0 }, *const m = f->mv + by * s + bx;
    const fc_mv_t l = bx ? m[-1] : z;
    if (!by) return l;
    const fc_mv_t u = m[-s], r = bx + n < s && !((bx | by) & 1 && n == 1) ? m[n - s] : bx ? m[-s - 1] : z;
    return (fc_mv_t){ (int16_t)fc_med(l.x, u.x, r.x), (int16_t)fc_med(l.y, u.y, r.y) };
}

// ---------------------------------------------------------------- a square decoded
static FC_FN int fc_mvd(fc_t *f, int e) {
    const unsigned c = FC_MVD + (unsigned)e * 12;
    if (!fc_bit(f, c)) return 0;
    int n = 1;
    while (n < 9 && fc_bit(f, c + (unsigned)n)) n++;
    if (n == 9) n += fc_eg(f, 2);
    return fc_raw(f) ? -n : n;
}
static FC_FN void fc_block(fc_t *f, uint8_t *d, int stride, unsigned kind) {
    int16_t c[64];
    uint8_t at[64];
    memset(c, 0, sizeof c);
    const unsigned sig = FC_SIG + kind * 64, las = FC_LAST + kind * 64, gt = FC_GT + kind * 15;
    int n = 0, i = 0;
    for (; i < 63; i++) if (fc_bit(f, sig + (unsigned)i)) { at[n++] = (uint8_t)i; if (fc_bit(f, las + (unsigned)i)) break; }
    if (i == 63) at[n++] = 63;
    const int last = at[n - 1];
    int big = 0;
    while (n--) {                       // from the last: small ones first
        const unsigned g = gt + (unsigned)(big > 4 ? 4 : big) * 3;
        int v = 1;
        if (fc_bit(f, g)) { v = 2; if (fc_bit(f, g + 1)) { v = 3; while (v < 14 && fc_bit(f, g + 2)) v++; if (v == 14) v += fc_eg(f, 0); } big++; }
        const int z = fc_zig[at[n]];
        v *= fc_step(f->q, z);
        c[z] = (int16_t)fc_clip(fc_raw(f) ? -v : v, -2048 * 8, 2047 * 8);
    }
    fc_idct_add(c, d, stride, last);
}
static FC_FN unsigned fc_mode(fc_t *f, int chroma) {
    const unsigned c = FC_MODE + (unsigned)chroma * 3;
    if (!fc_bit(f, c)) return 0;
    if (!fc_bit(f, c + 1)) return 1;
    return 2 + (unsigned)fc_bit(f, c + 2);
}
static FC_FN void fc_square(fc_t *f, int mx, int my) {
    const int s = f->mbw * 2, w = f->w, cw = w / 2;
    uint8_t *const fl = f->flag + my * 2 * s + mx * 2;
    fc_mv_t *const mv = f->mv + my * 2 * s + mx * 2;
    const uint8_t L = mx ? fl[-1] : 0, U = my ? fl[-s] : 0;
    uint8_t *const y0 = f->py + mx * 16, *const c0[2] = { f->pu + mx * 8, f->pv + mx * 8 };
    const uint8_t *const cu[2] = { f->uu + mx * 8, f->uv + mx * 8 };
    fc_mv_t v = { 0, 0 };
    uint8_t mode[4] = { 0, 0, 0, 0 }, all = 0;
    if (!f->key) {
        if (fc_bit(f, FC_SKIP + (L >> 2 & 1) + (U >> 2 & 1))) {
            fc_predict(f, y0, c0[0], c0[1], mx * 16, my * 16, 16, v);
            mv[0] = mv[1] = mv[s] = mv[s + 1] = v;
            fl[0] = fl[1] = fl[s] = fl[s + 1] = FB_SKIP;
            return;
        }
        all = (uint8_t)fc_bit(f, FC_INTRA + (L & 1) + (U & 1));
    } else all = FB_INTRA;
    uint8_t cmode = 0;
    if (all) {
        for (int i = 0; i < 4; i++) mode[i] = (uint8_t)fc_mode(f, 0);
        cmode = (uint8_t)fc_mode(f, 1);
        mv[0] = mv[1] = mv[s] = mv[s + 1] = v;
    } else if (fc_bit(f, FC_SPLIT)) {
        for (int i = 0; i < 4; i++) {
            const int bx = mx * 2 + (i & 1), by = my * 2 + (i >> 1);
            v = fc_guess(f, bx, by, 1);
            const int dx = fc_mvd(f, 0), dy = fc_mvd(f, 1);
            mv[(i & 1) + (i >> 1) * s] = v = fc_inside(f, bx * 8, by * 8, 8, v.x + dx, v.y + dy);
            const int cat = (i >> 1) * 4 * cw + (i & 1) * 4;
            fc_predict(f, y0 + (i >> 1) * 8 * w + (i & 1) * 8, c0[0] + cat, c0[1] + cat, bx * 8, by * 8, 8, v);
        }
    } else {
        v = fc_guess(f, mx * 2, my * 2, 2);
        const int dx = fc_mvd(f, 0), dy = fc_mvd(f, 1);
        v = fc_inside(f, mx * 16, my * 16, 16, v.x + dx, v.y + dy);
        mv[0] = mv[1] = mv[s] = mv[s + 1] = v;
        fc_predict(f, y0, c0[0], c0[1], mx * 16, my * 16, 16, v);
    }
    const unsigned kind = all ? 2 : 0;
    for (int i = 0; i < 4; i++) {
        const int bx = i & 1, by = i >> 1;
        uint8_t *const d = y0 + by * 8 * w + bx * 8, *const b = fl + by * s + bx;
        const int lf = bx || mx ? b[-1] : 0, uf = by || my ? b[-s] : 0;
        if (all) fc_intra(d, w, by ? d - w : f->uy + mx * 16 + bx * 8, mode[i], by || my, bx || mx);
        b[0] = all;
        if (fc_bit(f, FC_CBP + (unsigned)((lf >> 1 & 1) + (uf >> 1 & 1)))) { b[0] |= FB_NZ; fc_block(f, d, w, kind); }
    }
    uint8_t col = 0;
    for (int e = 0; e < 2; e++) {
        uint8_t *const d = c0[e];
        if (all) fc_intra(d, cw, cu[e], cmode, my, mx);
        if (fc_bit(f, FC_CBP + 3 + (unsigned)e * 3 + (L >> (3 + e) & 1) + (U >> (3 + e) & 1))) { col |= (uint8_t)(FB_U << e); fc_block(f, d, cw, kind + 1); }
    }
    fl[0] |= col; fl[1] |= col; fl[s] |= col; fl[s + 1] |= col;
}

// ---------------------------------------------------------------- the edges
static inline void fc_edge(uint8_t *p, int a, int b, int n, int al, int be, int tc) {      // a: across the edge, b: along it
    for (; n--; p += b) {
        const int p0 = p[-a], q0 = p[0], d = q0 - p0;
        if (d >= al || -d >= al) continue;
        const int p1 = p[-2 * a], q1 = p[a];
        if (p1 - p0 >= be || p0 - p1 >= be || q1 - q0 >= be || q0 - q1 >= be) continue;
        const int k = fc_clip((d * 4 + p1 - q1 + 4) >> 3, -tc, tc);
        p[-a] = fc_u8(p0 + k); p[0] = fc_u8(q0 - k);
        if (tc > 2) { p[-2 * a] = fc_u8(p1 + k / 2 - (p1 - p0) / 8); p[a] = fc_u8(q1 - k / 2 - (q1 - q0) / 8); }
    }
}
static inline int fc_seam(const fc_t *f, int i, int j) {     // 0 none, 1 a small one, 2 a strong one
    const uint8_t a = f->flag[i], b = f->flag[j];
    if ((a | b) & FB_INTRA) return 2;
    if ((a | b) & FB_NZ) return 1;
    const int x = f->mv[i].x - f->mv[j].x, y = f->mv[i].y - f->mv[j].y;
    return x > 3 || x < -3 || y > 3 || y < -3;
}
// Row my of the squares, in order. Vectors and dots from the picture before are smoothed ones, neighbours' (fc_intra) are not:
// so either once all are decoded, or each row with uy, uu, uv kept from before
static FC_FN void fc_smooth(fc_t *f, int my) {
    const int s = f->mbw * 2, w = f->w, cw = w / 2, q = f->q;
    const int al = (int)(((1u << (q / 6)) * (10 + 2 * (uint32_t)(q % 6))) >> 3) + 2, be = q / 4 + 2;
    if (q < 12) return;
    for (int by = my * 2; by < my * 2 + 2; by++)
        for (int bx = 0; bx < s; bx++) {
            const int i = by * s + bx;
            uint8_t *const y = f->py + (by & 1) * 8 * w + bx * 8;
            const bool even = !((bx | by) & 1);
            uint8_t *const c = f->pu + bx * 4, *const c2 = f->pv + bx * 4;      // (by is even where they are used)
            int k;
            if (bx && (k = fc_seam(f, i, i - 1)) != 0) {
                const int tc = 1 + (q * k >> 4);
                fc_edge(y, 1, w, 8, al, be, tc);
                if (even) { fc_edge(c, 1, cw, 8, al, be, 1 + tc / 2); fc_edge(c2, 1, cw, 8, al, be, 1 + tc / 2); }
            }
            if (by && (k = fc_seam(f, i, i - s)) != 0) {
                const int tc = 1 + (q * k >> 4);
                fc_edge(y, w, 1, 8, al, be, tc);
                if (even) { fc_edge(c, cw, 1, 8, al, be, 1 + tc / 2); fc_edge(c2, cw, 1, 8, al, be, 1 + tc / 2); }
            }
        }
}

// row my's dots are in cur
static inline void fc_row(fc_t *f, int my) {
    const int w = f->w, cw = w / 2;
    uint8_t *const c = f->cur + w * f->h;
    f->py = f->cur + my * 16 * w; f->pu = c + my * 8 * cw; f->pv = f->pu + cw * (f->h / 2);
    f->uy = f->py - w; f->uu = f->pu - cw; f->uv = f->pv - cw;
}

// a picture's start: n bytes at in[pos & mask]
static FC_FN void fc_begin(fc_t *f, const uint8_t *in, uint32_t pos, uint32_t mask, uint32_t n, bool key) {
    f->in = in; f->pos = pos; f->mask = mask; f->left = n; f->key = key;
    f->q = (uint8_t)fc_byte(f);
    if (f->q > 51) f->q = 51;
    if (key) memcpy(f->ctx, fc_ctx0, sizeof f->ctx);
    f->range = 0xFFFFFFFFu; f->code = 0;
    (void)fc_byte(f);                   // (the coder's first is always 0)
    for (int i = 0; i < 4; i++) f->code = f->code << 8 | fc_byte(f);
}

// ---------------------------------------------------------------- the sound: IMA ADPCM
static const int16_t fc_imas[89] FC_DATA = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
    22385, 24623, 27086, 29794, 32767 };
static const int8_t fc_imai[8] FC_DATA = { -1, -1, -1, -1, 2, 4, 6, 8 };
static inline int fc_ima(int *pred, int *idx, unsigned n) {
    const int s = fc_imas[*idx];
    int d = s >> 3;
    if (n & 1) d += s >> 2;
    if (n & 2) d += s >> 1;
    if (n & 4) d += s;
    *pred = fc_clip(*pred + (n & 8 ? -d : d), -32768, 32767);
    *idx = fc_clip(*idx + fc_imai[n & 7], 0, 88);
    return *pred;
}
