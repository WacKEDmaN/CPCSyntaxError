// makefilm.c - any film ffmpeg can read -> a .UBF for the Ultraboost's film window (SymbOS: UBFILM.EXE)
//
//   makefilm film.mp4 FILM.UBF [--rate 36] [--width 256] [--fps 12.5] [--sound 16000] [--stereo] [--start s] [--length s]
//            [--colours 32768 or 4096] [--name "the title"] [--noclean]
//
// --rate: KB a second in all, sound too: what the CPC has to carry from the M4 (see the README for what it can).
// Built with: gcc -O3 -march=x86-64-v2 -o makefilm.exe makefilm.c -lm       ffmpeg and ffprobe have to be on the PATH.
// The coding is firmware/src/filmcodec.h, the card's own decoder: every picture made here is decoded again and compared.
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../../firmware/src/filmcodec.h"
#ifdef _WIN32
#define popen _popen
#define pclose _pclose
#define RB "rb"
#else
#define RB "r"
#endif
static void die(const char *a, const char *b) { fprintf(stderr, "makefilm: %s%s\n", a, b ? b : ""); exit(1); }

// ---------------------------------------------------------------- the range coder, and what a bit costs (1/256 bit)
static uint32_t cost0[2049], cost1[2049];
typedef struct { uint8_t *p; uint32_t n; uint64_t low; uint32_t range, pend; uint8_t cache; } rc_t;
static void rc_shift(rc_t *r) {
    if (r->low < 0xFF000000u || r->low >> 32) {
        uint8_t c = r->cache;
        do { r->p[r->n++] = (uint8_t)(c + (uint8_t)(r->low >> 32)); c = 0xFF; } while (--r->pend);
        r->cache = (uint8_t)(r->low >> 24);
    }
    r->pend++; r->low = (r->low & 0x00FFFFFFu) << 8;
}
typedef struct { fc_t f; rc_t rc; bool dry; uint32_t bits; const uint8_t *src; fc_mv_t *old; double lam, slam; uint32_t used[2][FC_NCTX]; bool count; } enc_t;
static inline void B(enc_t *e, unsigned c, int b) {
    const uint32_t p = e->f.ctx[c];
    if (e->dry) { e->bits += b ? cost1[p] : cost0[p]; return; }
    if (e->count) e->used[b][c]++;
    const uint32_t bound = (e->rc.range >> 11) * p;
    if (!b) { e->rc.range = bound; e->f.ctx[c] = (uint16_t)(p + ((2048 - p) >> 5)); }
    else { e->rc.low += bound; e->rc.range -= bound; e->f.ctx[c] = (uint16_t)(p - (p >> 5)); }
    while (e->rc.range < 1u << 24) { e->rc.range <<= 8; rc_shift(&e->rc); }
}
static inline void Raw(enc_t *e, int b) {
    if (e->dry) { e->bits += 256; return; }
    e->rc.range >>= 1;
    if (b) e->rc.low += e->rc.range;
    while (e->rc.range < 1u << 24) { e->rc.range <<= 8; rc_shift(&e->rc); }
}
static void Eg(enc_t *e, int v, int k) { while (v >= 1 << k) { Raw(e, 1); v -= 1 << k++; } if (k < 16) Raw(e, 0); while (k--) Raw(e, v >> k & 1); }

// ---------------------------------------------------------------- a block's levels
static float dct[8][8];
static void fdct(const int *in, float *out) {       // -> 8 x the usual units
    float t[64];
    for (int y = 0; y < 8; y++) for (int u = 0; u < 8; u++) { float s = 0; for (int x = 0; x < 8; x++) s += dct[u][x] * (float)in[y * 8 + x]; t[y * 8 + u] = s; }
    for (int u = 0; u < 8; u++) for (int v = 0; v < 8; v++) { float s = 0; for (int y = 0; y < 8; y++) s += dct[v][y] * t[y * 8 + u]; out[v * 8 + u] = s * 8; }
}
static void put_block(enc_t *e, const int *lev, unsigned kind) {    // (lev in zigzag order, not all 0)
    const unsigned sig = FC_SIG + kind * 64, las = FC_LAST + kind * 64, gt = FC_GT + kind * 15;
    int last = 63;
    while (!lev[last]) last--;
    for (int i = 0; i < 63; i++) { B(e, sig + (unsigned)i, lev[i] != 0); if (lev[i]) { B(e, las + (unsigned)i, i == last); if (i == last) break; } }
    int big = 0;
    for (int i = last; i >= 0; i--) if (lev[i]) {
        const int a = abs(lev[i]);
        const unsigned g = gt + (unsigned)(big > 4 ? 4 : big) * 3;
        B(e, g, a > 1);
        if (a > 1) { B(e, g + 1, a > 2); if (a > 2) { int v = 3; while (v < 14) { B(e, g + 2, a > v); if (a == v) break; v++; } if (v == 14) Eg(e, a - 14, 0); } big++; }
        Raw(e, lev[i] < 0);
    }
}
static double blk_bits(enc_t *e, const int *lev, unsigned kind, unsigned cbp) {
    const bool d = e->dry; const uint32_t b = e->bits; e->dry = true; e->bits = 0;
    bool any = false;
    for (int i = 0; i < 64; i++) any |= lev[i] != 0;
    B(e, cbp, any); if (any) put_block(e, lev, kind);
    const double r = e->bits / 256.; e->dry = d; e->bits = b; return r;
}
// the prediction is at d (in cur): the levels that are worth their bits, the result at d; -> the cost
static double try_block(enc_t *e, const uint8_t *s, uint8_t *d, int stride, unsigned kind, unsigned cbp, int *lev) {
    int res[64]; float c[64];
    double zero = 0;
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { const int v = res[y * 8 + x] = s[y * stride + x] - d[y * stride + x]; zero += v * v; }
    memset(lev, 0, 64 * sizeof *lev);
    const double j0 = zero + e->lam * blk_bits(e, lev, kind, cbp);
    fdct(res, c);
    const float dz = kind >= 2 ? .36f : .24f;
    int n = 0, last = -1;
    double dist = 0;
    for (int i = 0; i < 64; i++) {
        const int z = fc_zig[i], st = fc_step(e->f.q, z);
        const float a = fabsf(c[z]);
        const int l = (int)(a / (float)st + dz);
        lev[i] = c[z] < 0 ? -l : l;
        if (l) { n++; last = i; }
        const double err = a - (double)l * st; dist += err * err / 64;
    }
    if (!n) return j0;
    double best = dist + e->lam * blk_bits(e, lev, kind, cbp);
    for (int i = last; i >= 0; i--) {           // each level one smaller, or gone: is it cheaper?
        if (!lev[i]) continue;
        const int was = lev[i], z = fc_zig[i], st = fc_step(e->f.q, z);
        if (abs(was) > 2 && i != last) continue;
        const double a = fabs(c[z]), e0 = a - abs(was) * (double)st, e1 = a - (abs(was) - 1) * (double)st;
        lev[i] = was < 0 ? was + 1 : was - 1;
        const double nd = dist + (e1 * e1 - e0 * e0) / 64, j = nd + e->lam * blk_bits(e, lev, kind, cbp);
        if (j < best) { best = j; dist = nd; } else lev[i] = was;
    }
    bool any = false;
    for (int i = 0; i < 64; i++) any |= lev[i] != 0;
    if (!any || j0 <= best) { memset(lev, 0, 64 * sizeof *lev); return j0; }
    int16_t q[64]; int la = 0;
    memset(q, 0, sizeof q);
    for (int i = 0; i < 64; i++) if (lev[i]) { la = i; q[fc_zig[i]] = (int16_t)fc_clip(lev[i] * fc_step(e->f.q, fc_zig[i]), -2048 * 8, 2047 * 8); }
    fc_idct_add(q, d, stride, la);
    return best;
}

// ---------------------------------------------------------------- a square: tried one way, or written
typedef struct { int kind; uint8_t mode[4], cmode; fc_mv_t mv[4]; int lev[6][64]; uint8_t dots[384]; double j; } sq_t;   // kind 0 skip, 1 one vector, 2 four, 3 intra
static void sq_dots(enc_t *e, int mx, int my, uint8_t *p, bool put) {
    const int w = e->f.w, cw = w / 2, luma = w * e->f.h, cs = cw * (e->f.h / 2);
    for (int y = 0; y < 16; y++) { uint8_t *q = e->f.cur + (my * 16 + y) * w + mx * 16; if (put) memcpy(q, p, 16); else memcpy(p, q, 16); p += 16; }
    for (int k = 0; k < 2; k++) for (int y = 0; y < 8; y++) { uint8_t *q = e->f.cur + luma + k * cs + (my * 8 + y) * cw + mx * 8; if (put) memcpy(q, p, 8); else memcpy(p, q, 8); p += 8; }
}
static void put_mvd(enc_t *e, int v, int k) {
    const unsigned c = FC_MVD + (unsigned)k * 12;
    const int a = abs(v);
    B(e, c, a > 0);
    if (!a) return;
    int n = 1;
    while (n < 9) { B(e, c + (unsigned)n, a > n); if (a == n) break; n++; }
    if (n == 9) Eg(e, a - 9, 2);
    Raw(e, v < 0);
}
static void put_mode(enc_t *e, int m, int chroma) { const unsigned c = FC_MODE + (unsigned)chroma * 3; B(e, c, m > 0); if (m) { B(e, c + 1, m > 1); if (m > 1) B(e, c + 2, m > 2); } }
static double ssd(const uint8_t *a, const uint8_t *b, int s, int n) { int v = 0; for (int y = 0; y < n; y++, a += s, b += s) for (int x = 0; x < n; x++) { const int d = a[x] - b[x]; v += d * d; } return v; }
static double sq_ssd(enc_t *e, int mx, int my) {
    const int w = e->f.w, cw = w / 2, luma = w * e->f.h, cs = cw * (e->f.h / 2), y = my * 16 * w + mx * 16, c = luma + my * 8 * cw + mx * 8;
    return ssd(e->src + y, e->f.cur + y, w, 16) + ssd(e->src + c, e->f.cur + c, cw, 8) + ssd(e->src + c + cs, e->f.cur + c + cs, cw, 8);
}
// writes q (real: its levels are there) or tries it (makes its levels); flags, vectors and dots are left as the decoder's
static void do_square(enc_t *e, int mx, int my, sq_t *q, bool real) {
    fc_t *f = &e->f;
    const int s = f->mbw * 2, w = f->w, cw = w / 2, luma = w * f->h, cs = cw * (f->h / 2);
    uint8_t *const fl = f->flag + my * 2 * s + mx * 2;
    fc_mv_t *const mv = f->mv + my * 2 * s + mx * 2;
    const uint8_t L = mx ? fl[-1] : 0, U = my ? fl[-s] : 0;
    e->dry = !real; e->bits = 0;
    double j = 0;
    const fc_mv_t z = { 0, 0 };
    if (!f->key) {
        B(e, FC_SKIP + (L >> 2 & 1) + (U >> 2 & 1), q->kind == 0);
        if (q->kind == 0) {
            if (!real) fc_predict(f, f->py + mx * 16, f->pu + mx * 8, f->pv + mx * 8, mx * 16, my * 16, 16, z);
            mv[0] = mv[1] = mv[s] = mv[s + 1] = z;
            fl[0] = fl[1] = fl[s] = fl[s + 1] = FB_SKIP;
            if (!real) q->j = sq_ssd(e, mx, my) + e->lam * e->bits / 256.;
            return;
        }
        B(e, FC_INTRA + (L & 1) + (U & 1), q->kind == 3);
    }
    if (q->kind == 3) {
        for (int i = 0; i < 4; i++) if (real) put_mode(e, q->mode[i], 0);       // (tried: chosen below, block by block)
        if (real) put_mode(e, q->cmode, 1);
        mv[0] = mv[1] = mv[s] = mv[s + 1] = z;
    } else {
        B(e, FC_SPLIT, q->kind == 2);
        for (int i = 0; i < (q->kind == 2 ? 4 : 1); i++) {
            const int bx = mx * 2 + (i & 1), by = my * 2 + (i >> 1), n = q->kind == 2 ? 1 : 2;
            const fc_mv_t g = fc_guess(f, bx, by, n);
            put_mvd(e, q->mv[i].x - g.x, 0); put_mvd(e, q->mv[i].y - g.y, 1);
            if (n == 2) mv[0] = mv[1] = mv[s] = mv[s + 1] = q->mv[0]; else mv[(i & 1) + (i >> 1) * s] = q->mv[i];
            const int up = (by & 1) * 4 * cw + bx * 4;
            if (!real) fc_predict(f, f->py + (by & 1) * 8 * w + bx * 8, f->pu + up, f->pv + up, bx * 8, by * 8, n * 8, q->mv[i]);
        }
    }
    const uint8_t all = q->kind == 3;
    const unsigned kind = all ? 2 : 0;
    j = e->lam * e->bits / 256.;
    for (int i = 0; i < 4; i++) {
        const int bx = i & 1, by = i >> 1, at = (my * 2 + by) * 8 * w + (mx * 2 + bx) * 8;
        uint8_t *const d = f->cur + at, *const b = fl + by * s + bx;
        const int lf = bx || mx ? b[-1] : 0, uf = by || my ? b[-s] : 0;
        const unsigned cbp = FC_CBP + (unsigned)((lf >> 1 & 1) + (uf >> 1 & 1));
        if (!real) {
            if (all) {
                double best = 1e30; int lev[64]; uint8_t keep[64] = { 0 };
                for (int m = 0; m < 4; m++) {
                    if ((m == 1 && !(by || my)) || (m == 2 && !(bx || mx)) || (m == 3 && !((by || my) && (bx || mx)))) continue;
                    fc_intra(d, w, d - w, m, by || my, bx || mx);
                    e->bits = 0; put_mode(e, m, 0);
                    const double k = e->lam * e->bits / 256. + try_block(e, e->src + at, d, w, kind, cbp, lev);
                    if (k < best) { best = k; q->mode[i] = (uint8_t)m; memcpy(q->lev[i], lev, sizeof lev); for (int y = 0; y < 8; y++) memcpy(keep + y * 8, d + y * w, 8); }
                }
                for (int y = 0; y < 8; y++) memcpy(d + y * w, keep + y * 8, 8);
                j += best;
            } else j += try_block(e, e->src + at, d, w, kind, cbp, q->lev[i]);
        }
        bool any = false;
        for (int k = 0; k < 64; k++) any |= q->lev[i][k] != 0;
        b[0] = (uint8_t)(all | (any ? FB_NZ : 0));
        if (real) { B(e, cbp, any); if (any) put_block(e, q->lev[i], kind); }
    }
    if (all && !real) {                             // the colours' way: the one with the least left
        double best = 1e30;
        const int c = luma + my * 8 * cw + mx * 8;
        for (int m = 0; m < 4; m++) {
            if ((m == 1 && !my) || (m == 2 && !mx) || (m == 3 && !(mx && my))) continue;
            double k = 0;
            for (int v = 0; v < 2; v++) { fc_intra(f->cur + c + v * cs, cw, f->cur + c + v * cs - cw, m, my, mx); k += ssd(e->src + c + v * cs, f->cur + c + v * cs, cw, 8); }
            if (k < best) { best = k; q->cmode = (uint8_t)m; }
        }
        e->bits = 0; put_mode(e, q->cmode, 1); j += e->lam * e->bits / 256.;
    }
    uint8_t col = 0;
    for (int v = 0; v < 2; v++) {
        const int at = luma + v * cs + my * 8 * cw + mx * 8;
        const unsigned cbp = FC_CBP + 3 + (unsigned)v * 3 + (L >> (3 + v) & 1) + (U >> (3 + v) & 1);
        if (!real) { if (all) fc_intra(f->cur + at, cw, f->cur + at - cw, q->cmode, my, mx); j += try_block(e, e->src + at, f->cur + at, cw, kind + 1, cbp, q->lev[4 + v]); }
        bool any = false;
        for (int k = 0; k < 64; k++) any |= q->lev[4 + v][k] != 0;
        if (any) col |= (uint8_t)(FB_U << v);
        if (real) { B(e, cbp, any); if (any) put_block(e, q->lev[4 + v], kind + 1); }
    }
    fl[0] |= col; fl[1] |= col; fl[s] |= col; fl[s + 1] |= col;
    q->j = j;
}

// ---------------------------------------------------------------- where it moved from
static int sad_at(enc_t *e, int x, int y, int n, fc_mv_t v) {
    const int w = e->f.w;
    const uint8_t *a = e->src + y * w + x, *r = e->f.ref + (y + (v.y >> 2)) * w + x + (v.x >> 2);
    uint8_t t[16 * 16];
    int s = w, k = 0;
    if ((v.x | v.y) & 3) {                          // (fc_move has one stride for both)
        const uint32_t fx = (unsigned)(v.x & 3) * 2, fy = (unsigned)(v.y & 3) * 2, ca = (8 - fx) * (8 - fy), cb = fx * (8 - fy), cc = (8 - fx) * fy, cd = fx * fy;
        const int r1 = cb || cd, d1 = cc || cd ? w : 0;
        for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) { const uint8_t *p = r + j * w + i; t[j * 16 + i] = (uint8_t)((p[0] * ca + p[r1] * cb + p[d1] * cc + p[d1 + r1] * cd + 32) >> 6); }
        r = t; s = 16;
    }
    for (int j = 0; j < n; j++, a += w, r += s) for (int i = 0; i < n; i++) k += abs(a[i] - r[i]);
    return k;
}
static double mv_cost(enc_t *e, fc_mv_t v, fc_mv_t g) { e->dry = true; e->bits = 0; put_mvd(e, v.x - g.x, 0); put_mvd(e, v.y - g.y, 1); return e->slam * e->bits / 256.; }
static fc_mv_t search(enc_t *e, int x, int y, int n, fc_mv_t g, const fc_mv_t *near, int nn, bool wide, double *cost) {
    fc_mv_t best = { 0, 0 };
    double c = 1e30;
#define TRY(vx, vy) do { const fc_mv_t v_ = fc_inside(&e->f, x, y, n, vx, vy); const double k_ = sad_at(e, x, y, n, v_) + mv_cost(e, v_, g); if (k_ < c) { c = k_; best = v_; } } while (0)
    TRY(0, 0); TRY(g.x, g.y);
    for (int i = 0; i < nn; i++) { TRY(near[i].x, near[i].y); }
    if (wide) for (int j = -32; j <= 32; j += 4) for (int i = -32; i <= 32; i += 4) TRY(i * 4, j * 4);
    best.x = (int16_t)(best.x & ~3); best.y = (int16_t)(best.y & ~3); c = 1e30; TRY(best.x, best.y); TRY(g.x, g.y);
    for (int st = 8; st >= 1; ) {
        const fc_mv_t o = best;
        TRY(o.x - st, o.y); TRY(o.x + st, o.y); TRY(o.x, o.y - st); TRY(o.x, o.y + st);
        if (st < 4) { TRY(o.x - st, o.y - st); TRY(o.x + st, o.y - st); TRY(o.x - st, o.y + st); TRY(o.x + st, o.y + st); }
        if (best.x == o.x && best.y == o.y) st >>= 1;
    }
    *cost = c;
    return best;
}

// ---------------------------------------------------------------- a picture; -> its bytes in out
static uint32_t encode(enc_t *e, const uint8_t *src, int q, bool key, uint8_t *out) {
    fc_t *f = &e->f;
    e->src = src; f->q = (uint8_t)q; f->key = key;
    if (key) memcpy(f->ctx, fc_ctx0, sizeof f->ctx);
    e->lam = 0.60 * pow(2, (q - 8) / 3.); e->slam = sqrt(e->lam);
    out[0] = (uint8_t)q;
    e->rc = (rc_t){ out + 1, 0, 0, 0xFFFFFFFFu, 1, 0 };
    static sq_t a, b;
    const int s = f->mbw * 2;
    memcpy(e->old, f->mv, sizeof(fc_mv_t) * (size_t)(s * f->mbh * 2));
    for (int my = 0; my < f->mbh; my++) for (int mx = 0; mx < f->mbw; mx++) {
        fc_row(f, my);
        sq_t *best = &a, *t = &b;
        best->j = 1e30;
#define CAND() do { do_square(e, mx, my, t, false); if (t->j < best->j) { sq_dots(e, mx, my, t->dots, false); sq_t *u = best; best = t; t = u; } } while (0)
        if (!key) {
            t->kind = 0; CAND();
            const int bx = mx * 2, by = my * 2;
            fc_mv_t near[6]; int nn = 0;
            const fc_mv_t *m = f->mv + by * s + bx;
            if (mx) near[nn++] = m[-1];
            if (my) { near[nn++] = m[-s]; if (mx < f->mbw - 1) near[nn++] = m[2 - s]; }
            near[nn++] = e->old[by * s + bx];
            if (mx < f->mbw - 1) near[nn++] = e->old[by * s + bx + 2];
            if (my < f->mbh - 1) near[nn++] = e->old[(by + 2) * s + bx];
            double c16, c8 = 0, k;
            const fc_mv_t g = fc_guess(f, bx, by, 2), v16 = search(e, mx * 16, my * 16, 16, g, near, nn, true, &c16);
            t->kind = 1; t->mv[0] = v16; CAND();
            t->kind = 1; t->mv[0] = fc_inside(f, mx * 16, my * 16, 16, g.x, g.y); CAND();
            t->kind = 2;
            for (int i = 0; i < 4; i++) {
                const int x = bx + (i & 1), y = by + (i >> 1);
                near[0] = v16;
                const fc_mv_t gg = fc_guess(f, x, y, 1);
                t->mv[i] = search(e, x * 8, y * 8, 8, gg, near, nn, false, &k); c8 += k;
                f->mv[y * s + x] = t->mv[i];
            }
            if (c8 < c16) CAND();
        }
        t->kind = 3; CAND();
        sq_dots(e, mx, my, best->dots, true);
        do_square(e, mx, my, best, true);
    }
    for (int i = 0; i < 5; i++) rc_shift(&e->rc);
    while (e->rc.n > 5 && !e->rc.p[e->rc.n - 1]) e->rc.n--;     // (the decoder reads 0 after the end)
    for (int y = 0; y < f->mbh; y++) { fc_row(f, y); fc_smooth(f, y); }
    return e->rc.n + 1;
}

// ---------------------------------------------------------------- the sound
typedef struct { int pred, idx; } ima_t;
static void ima_make(ima_t *c, const int16_t *s, int step, int n, uint8_t *out) {
    out[0] = (uint8_t)c->pred; out[1] = (uint8_t)(c->pred >> 8); out[2] = (uint8_t)c->idx; out[3] = 0;
    for (int i = 0; i < n; i++) {
        unsigned best = 0; int e = 1 << 30;
        for (unsigned k = 0; k < 16; k++) { int p = c->pred, x = c->idx; const int d = abs(fc_ima(&p, &x, k) - s[i * step]); if (d < e) { e = d; best = k; } }
        fc_ima(&c->pred, &c->idx, best);
        if (i & 1) out[4 + i / 2] |= (uint8_t)(best << 4); else out[4 + i / 2] = (uint8_t)best;
    }
}

static void w2(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void w4(uint8_t *p, uint32_t v) { w2(p, v); w2(p + 2, v >> 16); }
static double ask(const char *what, const char *file, const char *stream) {
    char cmd[2048], line[128] = "";
    snprintf(cmd, sizeof cmd, "ffprobe -v error %s -show_entries %s -of default=nw=1:nk=1 \"%s\"", stream, what, file);
    FILE *p = popen(cmd, "r");
    if (!p) die("ffprobe is not there", 0);
    if (!fgets(line, sizeof line, p)) line[0] = 0;
    pclose(p);
    double a = atof(line), b = 0;
    const char *s = strpbrk(line, "/:");
    if (s) b = atof(s + 1);
    return b > 0 ? a / b : s ? 0 : a;
}
static void setup(enc_t *e, int w, int h) {
    memset(e, 0, sizeof *e);
    fc_t *f = &e->f;
    f->w = (uint16_t)w; f->h = (uint16_t)h; f->mbw = (uint16_t)(w / 16); f->mbh = (uint16_t)(h / 16);
    const size_t n = (size_t)(w * h * 3 / 2), k = (size_t)(w / 8 * (h / 8));
    f->cur = calloc(n + 64, 1); f->ref = calloc(n + 64, 1); f->flag = calloc(k, 1); f->mv = calloc(k, sizeof(fc_mv_t)); e->old = calloc(k, sizeof(fc_mv_t));
}
int main(int argc, char **argv) {
    const char *in = 0, *outn = 0, *clean = "hqdn3d=1.5:1.5:5:5,";
    double rate = 36, fps = 0, start = 0, length = 0;
    const char *name = 0; int colours = 32768;
    int width = 256, sound = 16000, ch = 1, train = 0, q_only = -1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : "";
        if (!strcmp(a, "--rate")) { rate = atof(v); i++; }
        else if (!strcmp(a, "--width")) { width = atoi(v); i++; }
        else if (!strcmp(a, "--fps")) { fps = atof(v); i++; }
        else if (!strcmp(a, "--sound")) { sound = atoi(v); i++; }
        else if (!strcmp(a, "--start")) { start = atof(v); i++; }
        else if (!strcmp(a, "--length")) { length = atof(v); i++; }
        else if (!strcmp(a, "--name")) { name = v; i++; }
        else if (!strcmp(a, "--colours") || !strcmp(a, "--colors")) { colours = atoi(v); i++; if (colours != 32768 && colours != 4096) die("the colours: 32768 or 4096", 0); }
        else if (!strcmp(a, "--q")) { q_only = atoi(v); i++; }
        else if (!strcmp(a, "--stereo")) ch = 2;
        else if (!strcmp(a, "--noclean")) clean = "";
        else if (!strcmp(a, "--train")) train = 1;
        else if (a[0] == '-') die("unknown option ", a);
        else if (!in) in = a; else outn = a;
    }
    if (!in || !outn) { puts("makefilm film.mp4 FILM.UBF [--rate KB/s: 36] [--width 256] [--fps n] [--sound 16000 (0 none)] [--stereo] [--start s] [--length s] [--colours 32768 or 4096] [--name \"the title\"] [--noclean]"); return 1; }
    for (int i = 0; i <= 2048; i++) { cost0[i] = (uint32_t)(-log2((i ? i : 1) / 2048.) * 256 + .5); cost1[i] = (uint32_t)(-log2((i < 2048 ? 2048 - i : 1) / 2048.) * 256 + .5); }
    for (int u = 0; u < 8; u++) for (int x = 0; x < 8; x++) dct[u][x] = (float)((u ? .5 : sqrt(.125)) * cos((2 * x + 1) * u * 3.14159265358979 / 16));

    const double iw = ask("stream=width", in, "-select_streams v:0"), ih = ask("stream=height", in, "-select_streams v:0"), sar = ask("stream=sample_aspect_ratio", in, "-select_streams v:0");
    if (iw < 1 || ih < 1) die("no picture in ", in);
    const double shape = iw / ih * (sar > 0 ? sar : 1), ifps = ask("stream=avg_frame_rate", in, "-select_streams v:0");
    if (fps <= 0) { fps = ifps > 0 ? ifps : 12.5; for (int k = 1; ; k++) if (ifps / k <= 15.01) { fps = ifps / k; break; } }
    const uint32_t f100 = (uint32_t)(fps * 100 + .5);
    if (f100 < 100 || f100 > 6000) die("the pictures a second: 1 to 60", 0);
    width = (width + 8) / 16 * 16;
    int height = (int)(width / shape / 16 + .5) * 16;
    if (height < 16) height = 16;
    if (width < 32 || width > 512 || height > 256 || (uint32_t)(width * height) > FC_MAXDOTS) die("too large: 87040 dots at most (such as 352 x 240)", 0);
    char cut[128] = "", cmd[4096];
    if (start > 0) snprintf(cut, sizeof cut, "-ss %.3f ", start);
    if (length > 0) snprintf(cut + strlen(cut), sizeof cut - strlen(cut), "-t %.3f ", length);

    int16_t *pcm = 0; size_t pn = 0;
    if (sound) {
        snprintf(cmd, sizeof cmd, "ffmpeg -v error %s-i \"%s\" -vn -ac %d -ar %d -f s16le -", cut, in, ch, sound);
        FILE *p = popen(cmd, RB);
        size_t cap = 0, k;
        do { if (pn + 65536 > cap) { cap = cap * 2 + (1 << 20); pcm = realloc(pcm, cap * 2); } k = fread(pcm + pn, 2, 65536, p); pn += k; } while (k);
        pclose(p);
        if (!pn) sound = 0;
    }
    if (!sound) ch = 0;
    if (sound * ch / 2048. > rate * .5) fprintf(stderr, "note: the sound takes %.0f of the %.0f KB/s; less --sound, no --stereo or a higher --rate leaves the picture more\n", sound * ch / 2048., rate);
    snprintf(cmd, sizeof cmd, "ffmpeg -v error %s-i \"%s\" -an -vf \"fps=%u/100,scale=%d:%d:flags=lanczos:out_color_matrix=bt601:out_range=full,%sformat=yuvj420p\" -f rawvideo -", cut, in, f100, width, height, clean);

    const size_t dots = (size_t)(width * height), size = dots * 3 / 2;
    uint8_t *src = malloc(size), *was = malloc(size), *pk = malloc(1 << 20);
    static enc_t e; static fc_t d;
    setup(&e, width, height);
    { static enc_t t; setup(&t, width, height); d = t.f; }
    size_t cap = 0, n = 0;
    double *b1 = 0, *plan = 0;
    uint8_t *kf = 0;
    const double per = rate * 1024 / (f100 / 100.);
    uint8_t **pack = 0; uint32_t *plen = 0;
    double strict = 1;
    const uint32_t every = (uint32_t)(f100 * 8 / 100);          // a key picture each 8 s at the most
    for (int pass = q_only >= 0 ? 1 : 0; pass < 5; pass++) {
        FILE *p = popen(cmd, RB);
        if (!p) die("ffmpeg is not there", 0);
        size_t i = 0; uint32_t since = 0; double psnr = 0, got = 0, meant = 0;
        ima_t im[2] = { { 0, 0 }, { 0, 0 } };
        double qsum = 0;
        for (; fread(src, 1, size, p) == size; i++) {
            if (i >= cap) { cap = cap * 2 + 1024; b1 = realloc(b1, cap * sizeof *b1); plan = realloc(plan, cap * sizeof *plan); kf = realloc(kf, cap); pack = realloc(pack, cap * sizeof *pack); plen = realloc(plen, cap * sizeof *plen); }
            // sound first: its share is known
            uint32_t al = 0;
            uint8_t *o = pk + 6;
            if (sound) {
                const size_t s0 = 2 * (size_t)((uint64_t)i * (uint64_t)sound * 50 / f100), s1 = 2 * (size_t)((uint64_t)(i + 1) * (uint64_t)sound * 50 / f100), sn = s1 - s0;
                int16_t *t = calloc(sn * (size_t)ch, 2);
                for (size_t k = 0; k < sn * (size_t)ch; k++) if (s0 * (size_t)ch + k < pn) t[k] = pcm[s0 * (size_t)ch + k];
                for (int c = 0; c < ch; c++) { ima_make(&im[c], t + c, ch, (int)sn, o); o += 4 + sn / 2; al += (uint32_t)(4 + sn / 2); }
                free(t);
            }
            const bool same = i && !memcmp(src, was, size);
            bool key;
            if (pass == 0 || q_only >= 0) {
                double df = 0;
                for (size_t k = 0; k < dots; k++) df += abs(src[k] - was[k]);
                key = !i || since >= every || (df / (double)dots > 24 && since > (uint32_t)(f100 / 200));
                kf[i] = key;
            } else key = i < n ? kf[i] : false;
            memcpy(was, src, size);
            uint32_t vl = 0;
            int q = 28;
            if (same && !key) kf[i] = FC_SAME;
            else {
                if (q_only >= 0) q = q_only;
                else if (pass) {
                    const double off = meant > 20000 ? 6 * log2(got / meant) : 0;     // (what the first pass foretold wrongly)
                    q = (int)lround(plan[i < n ? i : n - 1] + off);
                }
                q = fc_clip(q - (key ? 2 : 0), 2, 51);
                qsum += q;
                uint8_t *sw = e.f.cur; e.f.cur = e.f.ref; e.f.ref = sw;
                e.count = train;
                vl = encode(&e, src, q, key, o);
                sw = d.cur; d.cur = d.ref; d.ref = sw;           // and decoded, as the card does
                fc_begin(&d, o, 0, 0xFFFFFFFFu, vl, key);
                for (int y = 0; y < d.mbh; y++) { fc_row(&d, y); for (int x = 0; x < d.mbw; x++) fc_square(&d, x, y); }
                for (int y = 0; y < d.mbh; y++) { fc_row(&d, y); fc_smooth(&d, y); }
                if (memcmp(d.cur, e.f.cur, size)) die("the decoder's picture is not the encoder's", 0);
            }
            if (key) since = 0;
            since++;
            double er = 0;
            for (size_t k = 0; k < dots; k++) { const int v = src[k] - e.f.cur[k]; er += v * v; }
            psnr += er / (double)dots;
            const uint32_t len = 2 + al + vl;
            pk[0] = (uint8_t)len; pk[1] = (uint8_t)(len >> 8); pk[2] = (uint8_t)(len >> 16); pk[3] = kf[i]; w2(pk + 4, al);
            if (!pass) { b1[i] = vl; pack[i] = 0; }
            else {
                if (!plen[i] || i >= n) pack[i] = 0;
                pack[i] = realloc(pack[i], len + 4); memcpy(pack[i], pk, len + 4);
                if (q_only < 0 && i < n) { got += vl; meant += b1[i] * pow(2, -(plan[i] - 28) / 6.7); }
            }
            plen[i] = pass ? len + 4 : 0;
            if (i % 50 == 0) { fprintf(stderr, "\rpass %d: %u pictures ", pass + 1, (unsigned)i); fflush(stderr); }
        }
        pclose(p);
        if (!i) die("ffmpeg gave no pictures", 0);
        n = i;
        const double sper = sound ? (double)sound / 2 * ch / (f100 / 100.) + 4 * ch + 6 : 6;
        if (pass) {                                 // would it run dry, sent at that rate from 1 s before?
            double lev = rate * 1024 * 1.5, low = 1e30, tot = 0;
            for (i = 0; i < n; i++) { lev = fmin(lev + per, 440 * 1024.); lev -= plen[i]; low = fmin(low, lev); tot += plen[i]; }
            fprintf(stderr, "\rpass %d: %u pictures of %d x %d, %.2f a second, %.1f KB/s, Y %.1f dB, mean q %.1f%s\n", pass + 1, (unsigned)n, width, height, f100 / 100., tot / 1024 / ((double)n * 100 / f100),
                    10 * log10(65025 / (psnr / (double)n)), qsum / (double)n, low < 0 && q_only < 0 ? " (would run dry: again)" : "");
            if (low >= 0 || q_only >= 0) break;
            strict *= .93;
        } else fprintf(stderr, "\rpass 1: %u pictures, looked at\n", (unsigned)n);
        // each stretch as fine as its bytes allow, the worst one first (a string pulled tight under what the CPC can send)
        double lev = rate * 1024 * 1.5 * .8;
        for (size_t s = 0; s < n; ) {
            double sum = 0, best = 1e30; size_t end = n - 1;
            for (i = s; i < n; i++) { sum += b1[i] + 4; const double r = (lev + (per * strict - sper) * (double)(i - s + 1)) / sum; if (r <= best) { best = r; end = i; } }
            if (best < .02) best = .02;
            const double q = 28 - 6.7 * log2(best);
            for (i = s; i <= end; i++) { plan[i] = fmin(fmax(q, 14), 49); lev = fmin(lev + per * strict - sper - b1[i] * pow(2, -(plan[i] - 28) / 6.7), 440 * 1024.); }
            if (lev < 0) lev = 0;
            s = end + 1;
        }
    }
    uint8_t head[FC_HEAD] = { 0 };
    uint32_t keys = 0, at = 0, big = 0;
    for (size_t i = 0; i < n; i++) { keys += kf[i] == FC_KEY; if (plen[i] > big) big = plen[i]; }
    memcpy(head, FC_MAGIC, 8);
    w2(head + 8, (uint32_t)width); w2(head + 10, (uint32_t)height); w2(head + 12, f100); w2(head + 14, (uint32_t)(shape * 1000 + .5)); w4(head + 16, (uint32_t)n);
    w2(head + 20, (uint32_t)sound); head[22] = (uint8_t)ch; head[23] = colours == 4096 ? 12 : 15; w4(head + 24, keys); w4(head + 28, FC_HEAD); w4(head + 32, FC_HEAD + keys * 8); w4(head + 36, big); w4(head + 40, (uint32_t)(rate * 1024));
    const char *nm = in; for (const char *k = in; *k; k++) if (*k == '/' || *k == '\\') nm = k + 1;
    if (name) nm = name;
    for (int i = 0; i < 19 && nm[i] && (name || nm[i] != '.'); i++) head[44 + i] = (uint8_t)nm[i];
    FILE *o = fopen(outn, "wb");
    if (!o) die("cannot write ", outn);
    fwrite(head, 1, FC_HEAD, o);
    at = FC_HEAD + keys * 8;
    for (size_t i = 0; i < n; i++) { if (kf[i] == FC_KEY) { uint8_t t[8]; w4(t, (uint32_t)i); w4(t + 4, at); fwrite(t, 1, 8, o); } at += plen[i]; }
    for (size_t i = 0; i < n; i++) fwrite(pack[i], 1, plen[i], o);
    fclose(o);
    fprintf(stderr, "%s: %u bytes, %u key pictures, the longest packet %u\n", outn, at, keys, big);
    if (train) { FILE *t = fopen("train.txt", "a"); for (int i = 0; i < FC_NCTX; i++) fprintf(t, "%u %u\n", e.used[0][i], e.used[1][i]); fclose(t); }
    return 0;
}
