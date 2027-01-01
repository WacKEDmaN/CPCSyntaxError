// film_hot.c - what a film's time goes into, compiled twice: here (in flash), and by film_hot_e.c for the SymbOS engine's place
// in SRAM (engine.h).
//
// Card memory is slow but for long runs (each new place costs 0.3 us), so a row of squares is made in a strip in SRAM, smoothed
// there, and written out in one go; and so are a drawing's rows, their low bytes and their high bytes apart.
#include "film_hot.h"
#ifndef FILM_HOT
#define FILM_HOT(name) name
#endif
#include "filmcodec.h"

// Core 1 leaves card memory to core 0 while that makes one of HDMI's rows: they have to be there in time
#if defined(UB_DEVICE) && UB_DEVICE
extern volatile bool dvi_live_in;
#define ROW_WAIT() while (dvi_live_in) { }
#else
#define ROW_WAIT() do { } while (0)
#endif
static FC_FN void words(uint8_t *to, const uint8_t *from, int n) {      // (n, to and from: multiples of 4)
    volatile uint32_t *d = (volatile uint32_t *)(void *)to;
    const uint32_t *s = (const uint32_t *)(const void *)from;
    for (n >>= 2; n >= 4; n -= 4, d += 4, s += 4) { ROW_WAIT(); const uint32_t a = s[0], b = s[1], c = s[2], e = s[3]; d[0] = a; d[1] = b; d[2] = c; d[3] = e; }
    while (n--) *d++ = *s++;
}
// A row of the picture's squares, decoded and smoothed. Smoothing the next row still changes this one's last two rows of dots, so
// the picture gets them then: `keep` has them meanwhile (FILM_KEEP bytes: Y, U, V), and the last one of each before smoothing.
// out: the picture (f->cur) as it is written
FC_FN void FILM_HOT(film_squares)(fc_t *g, int row, uint8_t *strip, uint8_t *keep, uint8_t *out) {
    fc_t *const f = (fc_t *)(void *)strip;              // (the odds and the coder in SRAM too)
    memcpy(f, g, sizeof *f);
    const int w = f->w, cw = w / 2, last = row == f->mbh - 1;
    uint8_t *const b = strip + ((sizeof *f + 7) & ~7u), *const k0 = b + 18 * w, *const k1 = k0 + 10 * cw, *const u = k1 + 10 * cw;
    f->py = b + 2 * w; f->pu = k0 + 2 * cw; f->pv = k1 + 2 * cw;
    f->uy = u; f->uu = u + w; f->uv = u + w + cw;
    if (row) { memcpy(b, keep, 2 * (size_t)w); memcpy(k0, keep + 2 * w, (size_t)w); memcpy(k1, keep + 3 * w, (size_t)w); memcpy(u, keep + 4 * w, 2 * (size_t)w); }
    for (int x = 0; x < f->mbw; x++) fc_square(f, x, row);
    memcpy(u, f->py + 15 * w, (size_t)w); memcpy(u + w, f->pu + 7 * cw, (size_t)cw); memcpy(u + w + cw, f->pv + 7 * cw, (size_t)cw);
    fc_smooth(f, row);
    const int up = row ? 2 : 0, n = 16 + up - (last ? 0 : 2), m = 8 + up - (last ? 0 : 2);
    uint8_t *const c = out + w * f->h;
    words(out + (row * 16 - up) * w, f->py - up * w, n * w);
    words(c + (row * 8 - up) * cw, f->pu - up * cw, m * cw);
    words(c + cw * (f->h / 2) + (row * 8 - up) * cw, f->pv - up * cw, m * cw);
    memcpy(keep, f->py + 14 * w, 2 * (size_t)w); memcpy(keep + 2 * w, f->pu + 6 * cw, (size_t)w); memcpy(keep + 3 * w, f->pv + 6 * cw, (size_t)w); memcpy(keep + 4 * w, u, 2 * (size_t)w);
    memcpy(g, f, sizeof *f);
}

// ---------------------------------------------------------------- the picture's dots: rows y to y1 of the drawing
#define D3(v) ((v) * 0x00100401u)               // (0 to 28, the same for all three)
static const uint32_t bayer[4][4] FC_DATA = { { D3(0), D3(16), D3(4), D3(20) }, { D3(24), D3(8), D3(28), D3(12) }, { D3(6), D3(22), D3(2), D3(18) }, { D3(28), D3(14), D3(26), D3(10) } };
// A row of the film from card memory: not through the cache (it is read once), in runs of 16 bytes
static FC_FN void fetch(uint32_t *to, const uint8_t *from, int n) {
#if defined(UB_DEVICE) && UB_DEVICE
    from += XIP_NOCACHE_NOALLOC_BASE - XIP_BASE;
    for (n = (n + 15) >> 4; n--;) {
        ROW_WAIT();
        __asm volatile("ldmia %0!, {r4, r5, r6, r8}\n stmia %1!, {r4, r5, r6, r8}" : "+r"(from), "+r"(to) : : "r4", "r5", "r6", "r8", "memory");
    }
#else
    memcpy(to, from, (size_t)n);
#endif
}
// What two dots' U and V add to their R, G, B, for one of the film's rows of them
static FC_FN void tints(const fc_t *f, int r, int32_t *c, uint32_t *t) {
    const int cw = f->w / 2, luma = f->w * f->h, cs = cw * (f->h / 2);
    uint8_t *const lu = (uint8_t *)t, *const lv = lu + ((cw + 15) & ~15);
    fetch((uint32_t *)(void *)lu, f->cur + luma + r * cw, cw); fetch((uint32_t *)(void *)lv, f->cur + luma + cs + r * cw, cw);
    for (int x = 0; x < cw; x++, c += 3) {
        const int U = lu[x] - 128, V = lv[x] - 128;
        c[0] = 359 * V >> 8; c[1] = (-88 * U - 183 * V) >> 8; c[2] = 454 * U >> 8;
    }
}
// row r of the film as colours, still as many dots as the film's: G, R, B with 10 bits each in a word (0 to 248)
static FC_FN void colours(const fc_t *f, int r, uint32_t *px, const int32_t *c, uint32_t *t) {
    const int w = f->w;
    fetch(t, f->cur + r * w, w);
    const uint16_t *y2 = (const uint16_t *)(const void *)t;
    uint32_t *p = px;
    for (uint32_t *const end = px + w; p != end; p += 2, c += 3) {
        const int ro = c[0], go = c[1], bo = c[2], Y2 = *y2++, Y0 = Y2 & 255, Y1 = Y2 >> 8;
        const uint32_t a = (uint32_t)fc_u8(Y0 + go) << 20 | (uint32_t)fc_u8(Y0 + ro) << 10 | fc_u8(Y0 + bo);
        const uint32_t b = (uint32_t)fc_u8(Y1 + go) << 20 | (uint32_t)fc_u8(Y1 + ro) << 10 | fc_u8(Y1 + bo);
        p[0] = a - (a >> 5 & 0x00701C07u); p[1] = b - (b >> 5 & 0x00701C07u);
    }
    px[-1] = px[0]; px[w] = px[w - 1];
}
FC_FN void FILM_HOT(film_dots)(const fc_t *f, uint8_t *to, uint8_t *to2, int ow, int oh, int stride, int y, int y1, int few, uint8_t *strip) {
    const int w = f->w, h = f->h;
    const uint32_t sx = ((uint32_t)w << 16) / (uint32_t)ow, sy = ((uint32_t)h << 16) / (uint32_t)oh;
    int32_t *const have = (int32_t *)(void *)strip, *const have_t = have + 2;    // (row r of the film is in row[r & 1]; and the U and V it has: from one call to the next)
    uint8_t *const lo = strip + FILM_DOTS_HAVE, *const hi = lo + ow;
    uint32_t *const row[2] = { (uint32_t *)(void *)(hi + ow) + 1, (uint32_t *)(void *)(hi + ow) + w + 3 }, *const mix = row[1] + w + 2, *const tmp = mix + w + 1;     // (a dot more at both ends)
    int32_t *const tint = (int32_t *)(void *)(tmp + w / 4 + 8);
    for (; y < y1; y++) {
        // that row: between two of the film's, in quarters
        int32_t v = (int32_t)(sy * (uint32_t)y + sy / 2) - 0x8000 + 0x2000;
        if (v < 0) v = 0;
        int r = v >> 16;
        uint32_t k = (uint32_t)v >> 14 & 3;
        if (r >= h - 1) { r = h - 1; k = 0; }
        for (int e = r; e <= r + (k != 0); e++) if (have[e & 1] != e) {
            if (*have_t != e / 2) { tints(f, e / 2, tint, tmp); *have_t = e / 2; }
            colours(f, e, row[e & 1], tint, tmp); have[e & 1] = e;
        }
        const uint32_t *px = row[r & 1];
        if (k) {
            const uint32_t *a = row[r & 1] - 1, *b = row[~r & 1] - 1;
            const uint32_t j = 4 - k;
            for (uint32_t *m = mix - 1, *const end = mix + w + 1; m != end; m += 2, a += 2, b += 2) {
                const uint32_t a0 = a[0], a1 = a[1], b0 = b[0], b1 = b[1];
                m[0] = (a0 * j + b0 * k) >> 2 & 0x0FF3FCFFu; m[1] = (a1 * j + b1 * k) >> 2 & 0x0FF3FCFFu;
            }
            px = mix;
        }
        // across it: between two of them in quarters, then the dither (under one of the 5 bits' steps), and the 5 bits of each
        const uint32_t *const di = bayer[y & 3];
        int32_t u = (int32_t)(sx / 2) - 0x8000 + 0x2000;
        uint32_t *l = (uint32_t *)(void *)lo, *m = (uint32_t *)(void *)hi;
        if (few) for (int x = 0; x < ow; x += 4) {  // 4 bits of each: under one of their steps, and the 5 bits that mean the same
            uint32_t a = 0, b = 0;
#define DOT(n) do { const uint32_t *const q = px + (u >> 16), fr = (uint32_t)u >> 14 & 3; \
                uint32_t v = q[0] * (4 - fr) + q[1] * fr; v += 2 * di[n] - (v >> 5 & 0x01F07C1Fu); v = v >> 5 & 0x01E0781Eu; v |= v >> 4 & 0x00100401u; \
                const uint32_t p = (v & 31) | (v >> 5 & 31 << 5) | (v >> 10 & 31 << 10); \
                a |= (p & 255) << (n * 8); b |= (p >> 8) << (n * 8); u += (int32_t)sx; } while (0)
            DOT(0); DOT(1); DOT(2); DOT(3);
#undef DOT
            *l++ = a; *m++ = b;
        } else for (uint32_t *const end = l + ow / 4; l != end;) {
            // (q0 x 4 + (q1 - q0) x fr is q0 x (4 - fr) + q1 x fr, whatever the fields borrow meanwhile. Dots 0 and 2, 1 and 3 go together)
#define DOT(p, n) uint32_t p; do { const uint32_t *const q = px + (u >> 16), q0 = q[0], q1 = q[1]; \
                const uint32_t v = (q1 - q0) * ((uint32_t)u >> 14 & 3) + di[n] + (q0 << 2); \
                p = (v >> 5 & 31) | (v >> 15 & 31) << 5 | (v >> 15 & 31 << 10); u += (int32_t)sx; } while (0)
            DOT(p0, 0); DOT(p1, 1); DOT(p2, 2); DOT(p3, 3);
#undef DOT
            p0 |= p2 << 16; p1 |= p3 << 16;
            *l++ = (p0 & 0x00FF00FFu) | (p1 & 0x00FF00FFu) << 8; *m++ = (p0 >> 8 & 0x00FF00FFu) | (p1 & 0xFF00FF00u);
        }
        words(to + y * stride, lo, ow);
        words(to2 + y * stride, hi, ow);
    }
}
