// pict.c - see pict.h. The decoders are this project's own: JPEG (baseline, extended and progressive, 8 bits), PNG (all of it,
// interlaced too), GIF (moving ones too) and BMP (1 to 32 bits a dot, not packed).
//
// The bytes come when the CPC has them. So a decoder goes on only while MARGIN bytes are there (more than its smallest step can
// want), or the file has been sent to its end; and it stops itself after a millisecond or so. What it keeps between is pict_t.
//
// The picture is kept with 24 bits a dot, turned the way up the camera noted (EXIF). One too large for its place is made smaller
// as it is decoded: a JPEG to 1/8 ... 7/8 of its size by a smaller cosine transform, the others to a half, a third ...
#include "pict.h"
#include "film.h"
#include "prog.h"
#include "engine.h"
#include "hal.h"
#include "v9990_port.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define MARGIN 2048u
#define POOL0  (PICT_RING + PICT_RING_SIZE)
#define POOL_N (PICT_END - POOL0)
#define MOST   16384                    // dots across or down in the file
enum { K_JPEG = 1, K_JPEG_P, K_PNG, K_GIF, K_BMP };

typedef struct { uint16_t fast[512]; uint32_t top[18]; int32_t delta[17]; uint8_t val[256]; } huff_t;     // JPEG: 9 bits at once, longer ones by their lengths
typedef struct { uint16_t fast[512], count[16], sym[288]; } zhuff_t;    // deflate's
typedef struct {
    uint8_t id, h, v, tq, td, ta, kx, ky;   // kx, ky: dots across and down kept of each square of 8 x 8
    uint8_t first;                          // its first square in an MCU
    uint8_t masked;                         // some of its numbers are left out: which of them are not 0 is kept
    uint16_t bw, bh, bytes;                 // squares across and down (its own scan's); bytes kept of each
    uint32_t at;                            // in an MCU's bytes
    int32_t pred;
} comp_t;
typedef struct {
    uint8_t num, state, kind, why, step, all_sent, moved, drawing, paused, whole;
    uint32_t size, wr, rd, skip, mask;
    // the picture: the file's dots, what is kept, and where dot x, y of the file goes
    int w, h, pw, ph, org, stepx, stepy, down;
    uint8_t turn;
    uint8_t *pic, *pool, *pool_end;         // (pool: what is free of its place)
    uint32_t done, all;                     // rows decoded, of how many
    uint8_t *clear, *clear_to;
    // JPEG
    huff_t dc[4], ac[4]; uint16_t q[4][64];
    comp_t c[4]; int nc, hmax, vmax, scale, mcux, mcuy, ri, togo, mcu, ns, ss, se, ah, al, eobrun, nblk, adobe;
    uint8_t sc[4]; bool prog, stored, cut; uint32_t mcu_bytes; uint8_t *coef;
    uint32_t bits; int cnt; bool mark;
    int16_t cosn[9][8][8];
    uint8_t blk[10][64], xmap[4][32], ymap[4][32], xsq[4][32], ysq[4][32];
    // PNG and deflate
    int depth, ctype, inter, pass, rowlen, bpp, px, py, rx; uint8_t filter; uint8_t old[8], pal[256][4], first[600]; int npal; bool key; uint16_t kr, kg, kb;
    uint32_t chunk; bool idat_end;
    uint8_t *row, *win; uint32_t wp, *sum; int sum_n, sum_y;
    int zstep, zlast, zlen, zover; uint32_t zbits; int zcnt;
    zhuff_t zl, zd;
    // GIF
    struct { uint16_t prev; uint8_t last, len; } *lzw; uint8_t *stack, *keep; uint8_t gpal[256][3];
    int gn, gtrans, gdisp, gdelay, gx, gy, gw, gh, gi, gcx, gcy, gclear, gnext, gsize, gprev, gmin, gsub, gframes, gloops, gred; bool gloop, gdead; uint32_t loop_at, due;
    uint8_t gfirst;
    // BMP
    int bbits, brow, bpad; bool bdown; uint32_t bm[4], bdata;
    // the drawing being made
    pict_draw_t d; int dy; uint32_t dlent; int32_t dhave[2];
    uint32_t us_dec, us_draw, us_max, n_draw, t_open, t_done;
    uint8_t job; int jx, jy, jx1, jy1;  // (a GIF's: job)
    uint32_t began;                     // this piece of work
    const uint8_t *test; uint32_t test_n, test_at;
} pict_t;
_Static_assert(sizeof(pict_t) <= PICT_LINES - PICT_MEM, "pict_t's 32K");
#define P ((pict_t *)(void *)hal_card_private(PICT_MEM))

volatile uint8_t pict_on;
static uint8_t pict_num;

static uint32_t us_now(void) { return (uint32_t)(hal_now_cycles() / 4); }
static inline bool late(const pict_t *s) { return us_now() - s->began > 1500u; }     // (a piece has taken 1.5 ms: enough)
static inline int clip8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

// ---------------------------------------------------------------- the file's bytes
static inline uint32_t have(const pict_t *s) { return s->wr - s->rd; }
static inline bool enough(const pict_t *s, uint32_t n) { return s->all_sent || have(s) >= n; }
static inline int peek(const pict_t *s, uint32_t i) { return i < have(s) ? hal_card_private(PICT_RING)[(s->rd + i) & s->mask] : 0; }
static inline int byte(pict_t *s) {
    if (s->rd == s->wr) return 0;
    return hal_card_private(PICT_RING)[s->rd++ & s->mask];
}
static int le16(const pict_t *s, uint32_t i) { return peek(s, i) | peek(s, i + 1) << 8; }
static uint32_t le32(const pict_t *s, uint32_t i) { return (uint32_t)le16(s, i) | (uint32_t)le16(s, i + 2) << 16; }
static int be16(const pict_t *s, uint32_t i) { return peek(s, i) << 8 | peek(s, i + 1); }
static uint32_t be32(const pict_t *s, uint32_t i) { return (uint32_t)be16(s, i) << 16 | (uint32_t)be16(s, i + 2); }
static void pass(pict_t *s, uint32_t n) { const uint32_t k = n < have(s) ? n : have(s); s->rd += k; if (!s->all_sent) s->skip += n - k; }

static void bad(pict_t *s, int why) { s->state = PICT_BAD; s->why = (uint8_t)why; }
static void finish(pict_t *s, bool cut) {
    s->state = cut ? PICT_CUT : PICT_DONE;
    s->t_done = us_now();
    if (!cut) s->done = s->all;
    s->moved++;
}
// room of the picture's place, from its end down
static void *take(pict_t *s, uint32_t n) {
    n = (n + 7) & ~7u;
    if (n > (uint32_t)(s->pool_end - s->pool)) return 0;
    return s->pool_end -= n;
}

// ---------------------------------------------------------------- the picture
// w x h dots come, in the file's own order; `turn` says how they lie (EXIF's number)
static bool lay(pict_t *s, int w, int h, uint8_t *at) {
    const bool side = s->turn > 4;
    s->pw = side ? h : w; s->ph = side ? w : h;
    const int px = 3, py = 3 * s->pw;
    int ox = 0, oy = 0;                     // where dot 0, 0 is
    switch (s->turn) {
    case 2: s->stepx = -px; s->stepy = py; ox = s->pw - 1; break;
    case 3: s->stepx = -px; s->stepy = -py; ox = s->pw - 1; oy = s->ph - 1; break;
    case 4: s->stepx = px; s->stepy = -py; oy = s->ph - 1; break;
    case 5: s->stepx = py; s->stepy = px; break;
    case 6: s->stepx = py; s->stepy = -px; ox = s->pw - 1; break;
    case 7: s->stepx = -py; s->stepy = -px; ox = s->pw - 1; oy = s->ph - 1; break;
    case 8: s->stepx = -py; s->stepy = px; oy = s->ph - 1; break;
    default: s->stepx = px; s->stepy = py; break;
    }
    s->org = oy * py + ox * px;
    s->pic = at;
    if (side) { const int t = s->w; s->w = s->h; s->h = t; }    // (from now on as it is seen)
    return true;
}
static inline void dot(pict_t *s, int x, int y, int r, int g, int b) {
    uint8_t *const p = s->pic + s->org + y * s->stepy + x * s->stepx;
    p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
}
// for the others than JPEG: one dot in `down` across and down is kept, and `more` bytes go beside it
static int fit(const pict_t *s, uint32_t more) {
    for (int n = 1; n <= 64; n++) {
        const uint32_t w = (uint32_t)(s->w + n - 1) / (uint32_t)n, h = (uint32_t)(s->h + n - 1) / (uint32_t)n;
        if ((uint64_t)w * h * 3 + more + (n > 1 ? w * 12 : 0) + 64 <= (uint32_t)(s->pool_end - s->pool)) return n;
    }
    return 0;
}
static bool place(pict_t *s, uint32_t more) {
    s->down = fit(s, more);
    if (!s->down) { bad(s, PICT_WHY_SIZE); return false; }
    const int n = s->down, w = (s->w + n - 1) / n, h = (s->h + n - 1) / n;
    if (n > 1) { s->sum = take(s, (uint32_t)w * 12); memset(s->sum, 0, (size_t)w * 12); }
    s->sum_n = 0; s->sum_y = -1;
    const uint32_t size = (uint32_t)(w * h * 3);
    lay(s, w, h, take(s, size));
    s->clear = s->pic; s->clear_to = s->pic + size;
    s->all = (uint32_t)s->h;
    s->state = PICT_BUSY;
    return true;
}
// the rows summed up so far into the picture
static void sum_out(pict_t *s) {
    const int n = s->down;
    if (s->sum_y < 0 || !s->sum_n) return;
    for (int x = 0; x < s->pw; x++) {
        const int across = (x + 1) * n > s->w ? s->w - x * n : n;
        const uint32_t k = (uint32_t)(across * s->sum_n), *a = s->sum + x * 3;
        dot(s, x, s->sum_y, (int)((a[0] + k / 2) / k), (int)((a[1] + k / 2) / k), (int)((a[2] + k / 2) / k));
    }
    memset(s->sum, 0, (size_t)s->pw * 12);
    s->sum_n = 0;
}
static inline void sum_dot(pict_t *s, int x, int r, int g, int b) {
    uint32_t *const a = s->sum + x / s->down * 3;
    a[0] += (uint32_t)r; a[1] += (uint32_t)g; a[2] += (uint32_t)b;
}
static void row_begin(pict_t *s, int y) { if (s->down > 1 && y / s->down != s->sum_y) { sum_out(s); s->sum_y = y / s->down; } }
static void row_end(pict_t *s, bool last) { if (s->down > 1) { s->sum_n++; if (last) sum_out(s); } }

// ---------------------------------------------------------------- JPEG
static const uint8_t zigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };
enum { J_MARK, J_SCAN, J_MAKE };

static bool huff_make(huff_t *h, const uint8_t n[17]) {
    uint32_t code = 0; int k = 0;
    memset(h->fast, 0, sizeof h->fast);
    for (int l = 1; l <= 16; l++) {
        h->delta[l] = k - (int)code;
        for (int i = 0; i < n[l]; i++, k++, code++)
            if (l <= 9 && code < 1u << l) for (uint32_t j = 0; j < 1u << (9 - l); j++) h->fast[(code << (9 - l) | j) & 511] = (uint16_t)(l << 8 | h->val[k]);
        if (code > 1u << l) return false;
        h->top[l] = code << (16 - l);
        code <<= 1;
    }
    h->top[17] = 0xFFFFFFFFu;
    return true;
}
static inline void fill(pict_t *s) {
    while (s->cnt <= 24) {
        uint32_t b = 0;
        if (!s->mark) {
            if (s->rd == s->wr) s->mark = true;
            else {
                b = (uint32_t)peek(s, 0);
                if (b != 0xFF) s->rd++;
                else {
                    uint32_t i = 1;
                    while (peek(s, i) == 0xFF && i < 64) i++;
                    if (peek(s, i) == 0 && i < have(s)) s->rd += i + 1; else { s->mark = true; b = 0; }
                }
            }
        }
        s->bits |= b << (24 - s->cnt); s->cnt += 8;
    }
}
static inline uint32_t get(pict_t *s, int n) {
    if (!n) return 0;
    if (s->cnt < n) fill(s);
    const uint32_t v = s->bits >> (32 - n);
    s->bits <<= n; s->cnt -= n;
    return v;
}
static inline int code(pict_t *s, const huff_t *h) {
    if (s->cnt < 16) fill(s);
    const unsigned e = h->fast[s->bits >> 23];
    int l = (int)(e >> 8);
    if (l) { s->bits <<= l; s->cnt -= l; return (int)(e & 255); }
    const uint32_t t = s->bits >> 16;
    for (l = 10; t >= h->top[l]; l++) { }
    if (l > 16) { s->bits <<= 16; s->cnt -= 16; return 0; }     // (not a code: the file is damaged)
    s->bits <<= l; s->cnt -= l;
    return h->val[((int)(t >> (16 - l)) + h->delta[l]) & 255];
}
static inline int extend(uint32_t v, int n) { return n && v < 1u << (n - 1) ? (int)v - (int)(1u << n) + 1 : (int)v; }
static inline int16_t low16(int v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

// kx x ky dots of a square from its lowest numbers
static void turn_back(const pict_t *s, const comp_t *c, const int16_t *f, uint8_t *out) {
    const int nx = c->kx, ny = c->ky;
    const uint16_t *const q = s->q[c->tq];
    int32_t t[64];
    int most = 0;                           // (columns with nothing in them)
    for (int u = 0; u < nx; u++) {
        int32_t in[8]; int top = -1;
        for (int v = 0; v < ny; v++) {
            int k = f[v * 8 + u] * (int)q[v * 8 + u];
            in[v] = k = k > 8191 ? 8191 : k < -8191 ? -8191 : k;
            if (k) top = v;
        }
        if (top >= 0) most = u + 1;
        for (int y = 0; y < ny; y++) {
            int32_t a = 0;
            for (int v = 0; v <= top; v++) a += s->cosn[ny][y][v] * in[v];
            a = (a + 512) >> 10;
            t[y * 8 + u] = a > 32767 ? 32767 : a < -32768 ? -32768 : a;     // (only a damaged file's are so large)
        }
    }
    for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++) {
        int32_t a = (128 << 16) + (1 << 15);
        for (int u = 0; u < most; u++) a += s->cosn[nx][x][u] * t[y * 8 + u];
        out[y * 8 + x] = (uint8_t)clip8(a >> 16);
    }
}
// the MCU in blk, as colours into the picture
static void mcu_out(pict_t *s, int mx, int my) {
    const int uw = s->hmax * s->scale, uh = s->vmax * s->scale;
    const int fw = s->turn > 4 ? s->ph : s->pw, fh = s->turn > 4 ? s->pw : s->ph;    // (as the file has them)
    const int x0 = mx * uw, y0 = my * uh;
    const int nx = x0 + uw > fw ? fw - x0 : uw, ny = y0 + uh > fh ? fh - y0 : uh;
    for (int y = 0; y < ny; y++) {
        const uint8_t *r[4];
        uint8_t *p = s->pic + s->org + (y0 + y) * s->stepy + x0 * s->stepx;
        const int st = s->stepx;
        for (int c = 0; c < s->nc; c++) r[c] = s->blk[s->c[c].first + s->ysq[c][y] * s->c[c].h] + s->ymap[c][y] * 8;
        if (s->nc == 1) for (int x = 0; x < nx; x++, p += st) p[0] = p[1] = p[2] = r[0][s->xsq[0][x] * 64 + s->xmap[0][x]];
        else for (int x = 0; x < nx; x++, p += st) {
            const int Y = r[0][s->xsq[0][x] * 64 + s->xmap[0][x]], u = r[1][s->xsq[1][x] * 64 + s->xmap[1][x]], v = r[2][s->xsq[2][x] * 64 + s->xmap[2][x]];
            int R = Y, G = u, B = v;
            if (s->nc == 3 ? s->adobe != 0 : s->adobe == 2) {
                const int cb = u - 128, cr = v - 128;
                R = clip8(Y + ((91881 * cr + 32768) >> 16)); G = clip8(Y - ((22554 * cb + 46802 * cr - 32768) >> 16)); B = clip8(Y + ((116130 * cb + 32768) >> 16));
            }
            if (s->nc == 4) {               // (four colours: Adobe's are the wrong way round)
                int K = r[3][s->xsq[3][x] * 64 + s->xmap[3][x]];
                if (s->adobe < 0) { R = 255 - R; G = 255 - G; B = 255 - B; K = 255 - K; }
                R = R * K / 255; G = G * K / 255; B = B * K / 255;
            }
            p[0] = (uint8_t)R; p[1] = (uint8_t)G; p[2] = (uint8_t)B;
        }
    }
}
// A square's numbers kept between scans: the lowest kx x ky, and (masked) a bit for each that is not 0
static uint8_t *square_at(const pict_t *s, const comp_t *c, int bx, int by) {
    const uint32_t m = (uint32_t)(by / c->v * s->mcux + bx / c->h);
    return s->coef + m * s->mcu_bytes + c->at + (uint32_t)((by % c->v) * c->h + bx % c->h) * c->bytes;
}
static void square_in(const comp_t *c, const uint8_t *at, int16_t *f) {
    memset(f, 0, 128);
    if (c->masked) {
        uint32_t m[2]; memcpy(m, at, 8); at += 8;
        for (int i = 0; i < 64; i++) if (m[i >> 5] >> (i & 31) & 1) f[i] = 1;
    }
    for (int y = 0; y < c->ky; y++, at += c->kx * 2) memcpy(f + y * 8, at, (size_t)c->kx * 2);
}
static void square_back(const comp_t *c, uint8_t *at, const int16_t *f) {
    if (c->masked) {
        uint32_t m[2] = { 0, 0 };
        for (int i = 0; i < 64; i++) if (f[i]) m[i >> 5] |= 1u << (i & 31);
        memcpy(at, m, 8); at += 8;
    }
    for (int y = 0; y < c->ky; y++, at += c->kx * 2) memcpy(at, f + y * 8, (size_t)c->kx * 2);
}
// a square of a file that is all in one go
static void square_whole(pict_t *s, comp_t *c, int16_t *f) {
    memset(f, 0, 128);
    int t = code(s, &s->dc[c->td]) & 15;
    c->pred += extend(get(s, t), t);
    f[0] = low16(c->pred);
    const huff_t *const h = &s->ac[c->ta];
    for (int k = 1; k < 64; k++) {
        const int rs = code(s, h), r = rs >> 4, n = rs & 15;
        if (!n) { if (r < 15) break; k += 15; continue; }
        k += r;
        const int v = extend(get(s, n), n);
        if (k < 64) f[zigzag[k]] = (int16_t)v;
    }
}
// a square's part in a progressive scan
static void square_part(pict_t *s, comp_t *c, int16_t *f) {
    const int al = s->al;
    if (!s->ss) {                           // the first number
        if (!s->ah) {
            const int t = code(s, &s->dc[c->td]) & 15;
            c->pred += extend(get(s, t), t);
            f[0] = low16((int)((uint32_t)c->pred << al));
        } else if (get(s, 1)) f[0] |= (int16_t)(1 << al);
        return;
    }
    const huff_t *const h = &s->ac[c->ta];
    if (!s->ah) {                           // others, for the first time
        for (int k = s->ss; k <= s->se; k++) {
            const int rs = code(s, h), r = rs >> 4, n = rs & 15;
            if (!n) {
                if (r < 15) { s->eobrun = (1 << r) - 1 + (int)get(s, r); break; }
                k += 15; continue;
            }
            k += r;
            const int v = (int)((uint32_t)extend(get(s, n), n) << al);
            if (k < 64) f[zigzag[k]] = low16(v);
        }
        return;
    }
    const int one = 1 << al;                // a bit more of them
    int k = s->ss;
    if (!s->eobrun) for (; k <= s->se; k++) {
        const int rs = code(s, h);
        int r = rs >> 4, v = 0;
        if (rs & 15) v = get(s, 1) ? one : -one;
        else if (r < 15) { s->eobrun = (1 << r) + (int)get(s, r); break; }
        for (; k <= s->se; k++) {
            int16_t *const p = &f[zigzag[k]];
            if (*p) { if (get(s, 1) && !(*p & one)) *p = (int16_t)(*p + (*p > 0 ? one : -one)); }
            else if (!r--) { if (v) *p = (int16_t)v; break; }
        }
    }
    if (s->eobrun) {
        for (; k <= s->se; k++) {
            int16_t *const p = &f[zigzag[k]];
            if (*p && get(s, 1) && !(*p & one)) *p = (int16_t)(*p + (*p > 0 ? one : -one));
        }
        s->eobrun--;
    }
}
static void restart(pict_t *s) {
    s->bits = 0; s->cnt = 0; s->mark = false; s->eobrun = 0;
    for (int i = 0; i < s->nc; i++) s->c[i].pred = 0;
    s->togo = s->ri;
}
// the largest of the eight sizes there is room for, now that the first scan says whether all must be kept until the last
static bool jpeg_place(pict_t *s, bool stored) {
    const uint32_t room = (uint32_t)(s->pool_end - s->pool) & ~7u;
    int n = 8;
    for (int more = 1;; more ? (void)(more = 0) : (void)(more = 1, n--)) {      // (more: the colours' squares cover more, so more dots of them, if there is room)
        if (!n) { bad(s, PICT_WHY_SIZE); return false; }
        s->mcu_bytes = 0;
        for (int i = 0; i < s->nc; i++) {
            comp_t *const c = &s->c[i];
            const int kx = more ? n * s->hmax / c->h : n, ky = more ? n * s->vmax / c->v : n;
            c->kx = (uint8_t)(kx > 8 ? 8 : kx); c->ky = (uint8_t)(ky > 8 ? 8 : ky);
            c->masked = c->kx * c->ky < 64 && c->kx * c->ky > 1;
            c->bytes = (uint16_t)(c->kx * c->ky * 2 + (c->masked ? 8 : 0));
            c->at = s->mcu_bytes;
            s->mcu_bytes += (uint32_t)(c->bytes * c->h * c->v);
        }
        s->mcu_bytes = (s->mcu_bytes + 3) & ~3u;
        const uint64_t w = (uint64_t)(s->w * n + 7) / 8, h = (uint64_t)(s->h * n + 7) / 8, rows = (uint64_t)s->mcuy;
        const uint64_t out = w * h * 3, line = w * 3 * (uint64_t)(n * s->vmax), kept = (uint64_t)s->mcux * s->mcu_bytes;
        uint64_t need = out;
        if (stored) {                       // the picture is made over the numbers, from the top, while they are read: they lie at the end
            const uint64_t a = line + kept * rows, b = line * rows + kept;
            need = s->turn > 2 ? out + kept * rows : a > b ? a : b;
        }
        if (need + 8 <= room) break;
    }
    s->scale = n; s->stored = stored;
    const int w = (s->w * n + 7) / 8, h = (s->h * n + 7) / 8;
    for (int i = 0; i < s->nc; i++) for (int k = 0; k < n * s->hmax || k < n * s->vmax; k++) {     // which square and dot of each colour a dot of the MCU has
        const comp_t *const c = &s->c[i];
        const int x = k * c->h * c->kx / (n * s->hmax), y = k * c->v * c->ky / (n * s->vmax);
        if (k < n * s->hmax) { s->xsq[i][k] = (uint8_t)(x / c->kx); s->xmap[i][k] = (uint8_t)(x % c->kx); }
        if (k < n * s->vmax) { s->ysq[i][k] = (uint8_t)(y / c->ky); s->ymap[i][k] = (uint8_t)(y % c->ky); }
    }
    for (int m = 1; m <= 8; m++) for (int x = 0; x < m; x++) for (int u = 0; u < m; u++)       // cos((2x + 1) u pi / 2m) / 2, / root 2 for u 0; x 8192
        s->cosn[m][x][u] = (int16_t)((int)(4096.0f * (u ? cosf((float)((2 * x + 1) * u) * 3.14159265f / (float)(2 * m)) : 0.70710678f) + 8192.5f) - 8192);   // (rounded; lrintf would be put in SRAM)
    if (stored) {
        const uint32_t size = (uint32_t)(s->mcux * s->mcuy) * s->mcu_bytes;
        s->coef = s->pool + (room - size);
        s->clear = s->coef; s->clear_to = s->coef + size;
        lay(s, w, h, s->pool);
        s->all = (uint32_t)s->mcuy;
    } else {
        lay(s, w, h, s->pool);
        s->clear = s->pic; s->clear_to = s->pic + w * h * 3;
        s->all = (uint32_t)s->mcuy;
    }
    s->clear_to = s->pool + (((uint32_t)(s->clear_to - s->pool) + 3) & ~3u);
    if (!stored) s->state = PICT_BUSY;      // (there is something to see as it comes)
    return true;
}
static uint32_t jpeg_marker(pict_t *s) {    // the next part of the file
    while (have(s) && peek(s, 0) != 0xFF) s->rd++;
    while (have(s) > 1 && peek(s, 1) == 0xFF) s->rd++;
    if (have(s) < 4) {
        if (!s->all_sent) return 0;
        if (have(s) < 2 || peek(s, 1) != 0xD9) {                    // (cut short: what there is)
            if (!s->pic) bad(s, PICT_WHY_FILE);
            else if (s->stored) { s->step = J_MAKE; s->mcu = 0; s->state = PICT_BUSY; s->cut = true; } else finish(s, true);
            return 1;
        }
    }
    const int m = peek(s, 1);
    if (m == 0xD9) {
        s->rd += 2;
        if (!s->pic) bad(s, PICT_WHY_FILE);
        else if (s->stored) { s->step = J_MAKE; s->mcu = 0; s->state = PICT_BUSY; } else finish(s, false);
        return 1;
    }
    if (m == 0 || m == 1 || (m >= 0xD0 && m <= 0xD8)) { s->rd += 2; return 1; }
    const uint32_t n = (uint32_t)be16(s, 2);
    if (n < 2) { bad(s, PICT_WHY_FILE); return 1; }
    const bool read = m == 0xC4 || m == 0xDB || m == 0xDA || m == 0xDD || (m >= 0xC0 && m <= 0xCF);
    if (!enough(s, read ? n + 2 : n + 2 < 1024 ? n + 2 : 1024)) return 0;
    if (read && have(s) < n + 2) { bad(s, PICT_WHY_FILE); return 1; }
    uint32_t at = 4; const uint32_t end = n + 2;
    switch (m) {
    case 0xDB:
        while (at < end) {
            const int pq = peek(s, at++);
            uint16_t *const q = s->q[pq & 3];
            for (int i = 0; i < 64; i++) { if (pq >> 4) { q[zigzag[i]] = (uint16_t)be16(s, at); at += 2; } else q[zigzag[i]] = (uint16_t)peek(s, at++); }
        }
        break;
    case 0xC4:
        while (at + 17 <= end) {
            const int tc = peek(s, at++);
            huff_t *const h = tc >> 4 ? &s->ac[tc & 3] : &s->dc[tc & 3];
            uint8_t k[17]; int sum = 0;
            for (int i = 1; i <= 16; i++) sum += k[i] = (uint8_t)peek(s, at++);
            if (sum > 256 || at + (uint32_t)sum > end) { bad(s, PICT_WHY_FILE); return 1; }
            memset(h->val, 0, 256);
            for (int i = 0; i < sum; i++) h->val[i] = (uint8_t)peek(s, at++);
            if (!huff_make(h, k)) { bad(s, PICT_WHY_FILE); return 1; }
        }
        break;
    case 0xDD: s->ri = be16(s, 4); break;
    case 0xE1:                              // EXIF: which way up it was taken
        if (n >= 20 && be32(s, 4) == 0x45786966u) {
            const bool le = peek(s, 10) == 'I';
            const uint32_t ifd = 10 + (le ? le32(s, 14) : be32(s, 14));
            const int k = ifd < 900 ? le ? le16(s, ifd) : be16(s, ifd) : 0;
            for (int i = 0; i < k && ifd + 2 + (uint32_t)i * 12 + 12 <= (end < 1024 ? end : 1024); i++) {
                const uint32_t e = ifd + 2 + (uint32_t)i * 12;
                if ((le ? le16(s, e) : be16(s, e)) == 0x0112) { const int o = le ? le16(s, e + 8) : be16(s, e + 8); if (o >= 1 && o <= 8 && !s->nc) s->turn = (uint8_t)o; }
            }
        }
        break;
    case 0xEE:                              // Adobe's: how the colours are meant
        if (n >= 14 && be32(s, 4) == 0x41646F62u) s->adobe = peek(s, 15);
        break;
    case 0xC0: case 0xC1: case 0xC2: {
        if (s->nc) { bad(s, PICT_WHY_FILE); return 1; }
        const int nc = peek(s, 9);
        s->h = be16(s, 5); s->w = be16(s, 7);
        if (peek(s, 4) != 8 || (nc != 1 && nc != 3 && nc != 4)) { bad(s, PICT_WHY_SORT); return 1; }
        if (!s->w || !s->h || n < 8u + 3u * (uint32_t)nc) { bad(s, PICT_WHY_FILE); return 1; }
        if (s->w > MOST || s->h > MOST) { bad(s, PICT_WHY_SIZE); return 1; }
        s->prog = m == 0xC2; s->kind = s->prog ? K_JPEG_P : K_JPEG;
        s->hmax = s->vmax = 1; s->nblk = 0;
        for (int i = 0; i < nc; i++) {
            comp_t *const c = &s->c[i];
            c->id = (uint8_t)peek(s, 10 + (uint32_t)i * 3); c->h = (uint8_t)(peek(s, 11 + (uint32_t)i * 3) >> 4); c->v = peek(s, 11 + (uint32_t)i * 3) & 15; c->tq = peek(s, 12 + (uint32_t)i * 3) & 3;
            if (nc == 1) c->h = c->v = 1;   // (one colour: its scan is square by square whatever this says)
            if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) { bad(s, PICT_WHY_FILE); return 1; }
            if (c->h > s->hmax) s->hmax = c->h;
            if (c->v > s->vmax) s->vmax = c->v;
            c->first = (uint8_t)s->nblk; s->nblk += c->h * c->v;
        }
        if (s->nblk > 10) { bad(s, PICT_WHY_SORT); return 1; }
        s->nc = nc;
        s->mcux = (s->w + 8 * s->hmax - 1) / (8 * s->hmax); s->mcuy = (s->h + 8 * s->vmax - 1) / (8 * s->vmax);
        for (int i = 0; i < nc; i++) {
            comp_t *const c = &s->c[i];
            c->bw = (uint16_t)(((s->w * c->h + s->hmax - 1) / s->hmax + 7) / 8); c->bh = (uint16_t)(((s->h * c->v + s->vmax - 1) / s->vmax + 7) / 8);
        }
        break;
    }
    case 0xC3: case 0xC5: case 0xC6: case 0xC7: case 0xC9: case 0xCA: case 0xCB: case 0xCD: case 0xCE: case 0xCF: bad(s, PICT_WHY_SORT); return 1;
    case 0xDA: {
        const int ns = peek(s, 4);
        if (!s->nc || ns < 1 || ns > s->nc || n < 6u + 2u * (uint32_t)ns) { bad(s, PICT_WHY_FILE); return 1; }
        s->ns = ns;
        for (int i = 0; i < ns; i++) {
            int k = 0;
            while (k < s->nc && s->c[k].id != peek(s, 5 + (uint32_t)i * 2)) k++;
            if (k == s->nc) { bad(s, PICT_WHY_FILE); return 1; }
            s->sc[i] = (uint8_t)k;
            s->c[k].td = (uint8_t)(peek(s, 6 + (uint32_t)i * 2) >> 4 & 3); s->c[k].ta = peek(s, 6 + (uint32_t)i * 2) & 3;
        }
        s->ss = peek(s, 5 + (uint32_t)ns * 2); s->se = peek(s, 6 + (uint32_t)ns * 2); s->ah = peek(s, 7 + (uint32_t)ns * 2) >> 4; s->al = peek(s, 7 + (uint32_t)ns * 2) & 15;
        if (!s->prog) { s->ss = 0; s->se = 63; s->ah = s->al = 0; }
        if (s->ss > 63 || s->se > 63 || s->ss > s->se || s->al > 13 || (s->ss && ns > 1)) { bad(s, PICT_WHY_FILE); return 1; }
        if (!s->pic && !jpeg_place(s, s->prog || ns < s->nc)) return 1;
        if (!s->stored && ns < s->nc) { bad(s, PICT_WHY_FILE); return 1; }
        const comp_t *const c = &s->c[s->sc[0]];
        if (s->ss && c->kx * c->ky == 1) break;             // (numbers this size has no use for)
        restart(s);
        s->mcu = 0; s->step = J_SCAN;
        break;
    }
    default: break;
    }
    pass(s, end);
    return 5;
}
static uint32_t jpeg_scan(pict_t *s) {      // a few MCUs
    int16_t f[64];
    const comp_t *const one = &s->c[s->sc[0]];
    const int wide = s->ns > 1 || s->nc == 1 ? s->mcux : one->bw, all = wide * (s->ns > 1 || s->nc == 1 ? s->mcuy : one->bh);
    uint32_t cost = 0;
    while (s->mcu < all && cost < 1000 && !late(s)) {
        if (!enough(s, MARGIN)) break;
        if (s->ri && !s->togo) {            // the marker between two stretches
            s->cnt = 0; s->bits = 0;
            while (have(s) > 1 && !(peek(s, 0) == 0xFF && (peek(s, 1) & 0xF8) == 0xD0)) {
                if (peek(s, 0) == 0xFF && peek(s, 1) != 0 && peek(s, 1) != 0xFF) break;
                s->rd++;
            }
            if (have(s) > 1 && (peek(s, 1) & 0xF8) == 0xD0) s->rd += 2;
            restart(s);
        }
        const int x = s->mcu % wide, y = s->mcu / wide;
        for (int i = 0; i < s->ns; i++) {
            comp_t *const c = &s->c[s->sc[i]];
            const int n = s->ns > 1 ? c->h * c->v : 1;
            for (int b = 0; b < n; b++) {
                if (s->stored) {
                    if (s->ss && !s->ah && s->eobrun) { s->eobrun--; continue; }
                    uint8_t *const at = s->ns > 1 ? s->coef + (uint32_t)s->mcu * s->mcu_bytes + c->at + (uint32_t)b * c->bytes : square_at(s, c, x, y);
                    square_in(c, at, f);
                    if (s->prog) square_part(s, c, f); else square_whole(s, c, f);
                    square_back(c, at, f);
                    cost += 8;
                } else {
                    square_whole(s, c, f);
                    turn_back(s, c, f, s->blk[c->first + b]);
                    cost += 14;
                }
            }
        }
        if (!s->stored) { mcu_out(s, x, y); cost += 10; if (x == wide - 1) { s->done = (uint32_t)y + 1; s->moved++; } }
        else cost++;
        s->mcu++; s->togo--;
        if (s->mark && s->rd == s->wr && s->all_sent) {     // (the file ends in the middle)
            if (!s->stored) { finish(s, true); return cost; }
            s->mcu = all;
        }
    }
    if (s->mcu >= all) s->step = J_MARK;
    return cost;
}
static uint32_t jpeg_make(pict_t *s) {      // the numbers kept -> the picture, over them
    int16_t f[64];
    uint32_t cost = 0;
    const int all = s->mcux * s->mcuy;
    while (s->mcu < all && cost < 1000 && !late(s)) {
        const uint8_t *const at = s->coef + (uint32_t)s->mcu * s->mcu_bytes;
        for (int i = 0; i < s->nc; i++) {
            const comp_t *const c = &s->c[i];
            for (int b = 0; b < c->h * c->v; b++) { square_in(c, at + c->at + (uint32_t)b * c->bytes, f); turn_back(s, c, f, s->blk[c->first + b]); cost += 11; }
        }
        mcu_out(s, s->mcu % s->mcux, s->mcu / s->mcux);
        cost += 10;
        if (++s->mcu % s->mcux == 0) s->done = (uint32_t)(s->mcu / s->mcux);
    }
    if (s->mcu >= all) finish(s, s->cut);
    return cost;
}

// ---------------------------------------------------------------- PNG
static int png_len(const pict_t *s, int w) { return (w * s->depth * (s->ctype == 2 ? 3 : s->ctype == 4 ? 2 : s->ctype == 6 ? 4 : 1) + 7) / 8; }
static const uint8_t ax[7] = { 0, 4, 0, 2, 0, 1, 0 }, ay[7] = { 0, 0, 4, 0, 2, 0, 1 }, bx[7] = { 8, 8, 4, 4, 2, 2, 1 }, by[7] = { 8, 8, 8, 4, 4, 2, 2 };
static void png_pass(pict_t *s) {           // the next of the seven that has anything in it (7: that was all)
    for (;; s->pass++) {
        if (s->pass > 6) return;
        const int w = (s->w - ax[s->pass] + bx[s->pass] - 1) / bx[s->pass], h = (s->h - ay[s->pass] + by[s->pass] - 1) / by[s->pass];
        if (w > 0 && h > 0) { s->rowlen = png_len(s, w); s->px = w; s->py = h; memset(s->row, 0, (size_t)s->rowlen); s->rx = -1; s->sum_n = 0; return; }
    }
}
static void png_row(pict_t *s, int y) {            // a row is there: into the picture
    const uint8_t *const r = s->row;
    const int d = s->depth, t = s->ctype, w = s->px, one = (1 << (d > 8 ? 8 : d)) - 1;
    const int st = s->inter ? bx[s->pass] : 1, off = s->inter ? ax[s->pass] : 0;
    if (!s->inter) row_begin(s, y);
    for (int i = 0; i < w; i++) {
        int R, G, B, A = 255;
        if (d < 8) {
            const int v = r[i * d >> 3] >> (8 - d - (i * d & 7)) & one;
            if (t == 3) { R = s->pal[v][0]; G = s->pal[v][1]; B = s->pal[v][2]; A = s->pal[v][3]; }
            else { R = G = B = v * 255 / one; if (s->key && v == s->kr) A = 0; }
        } else {
            const int b = d >> 3;           // (16 bits: the high byte)
            const uint8_t *const p = r + i * s->bpp;
#define W16(k) (b == 2 ? p[(k) * 2] << 8 | p[(k) * 2 + 1] : p[k])
            switch (t) {
            case 0: R = G = B = p[0]; if (s->key && W16(0) == s->kr) A = 0; break;
            case 2: R = p[0]; G = p[b]; B = p[2 * b]; if (s->key && W16(0) == s->kr && W16(1) == s->kg && W16(2) == s->kb) A = 0; break;
            case 3: R = s->pal[p[0]][0]; G = s->pal[p[0]][1]; B = s->pal[p[0]][2]; A = s->pal[p[0]][3]; break;
            case 4: R = G = B = p[0]; A = p[b]; break;
            default: R = p[0]; G = p[b]; B = p[2 * b]; A = p[3 * b]; break;
            }
        }
        if (A != 255) { const int k = 255 * (255 - A) + 127; R = (R * A + k) / 255; G = (G * A + k) / 255; B = (B * A + k) / 255; }     // (on white)
        const int x = off + i * st;
        if (!s->inter) { if (s->down > 1) sum_dot(s, x, R, G, B); else dot(s, x, y, R, G, B); }
        else if (s->down > 1) { if (x % s->down == 0 && y % s->down == 0) dot(s, x / s->down, y / s->down, R, G, B); }
        else {                              // (as large as the dots still missing round it)
            const int bw = st >> (s->pass & 1), bh = s->pass ? by[s->pass] >> (~s->pass & 1) : 8;
            for (int v = y; v < y + bh && v < s->h; v++) for (int u = x; u < x + bw && u < s->w; u++) dot(s, u, v, R, G, B);
        }
    }
    if (!s->inter) row_end(s, y == s->h - 1);
}
static void png_byte(pict_t *s, int b) {    // a byte unpacked
    if (s->pass > 6) return;
    if (s->rx < 0) { s->filter = (uint8_t)b; s->rx = 0; memset(s->old, 0, 8); return; }
    uint8_t *const p = s->row + s->rx;
    const int k = s->rx % s->bpp, a = s->rx >= s->bpp ? p[-s->bpp] : 0, up = *p, c = s->old[k];
    int v = b;
    switch (s->filter) {
    case 1: v += a; break;
    case 2: v += up; break;
    case 3: v += (a + up) >> 1; break;
    case 4: {
        const int e = a + up - c, pa = e > a ? e - a : a - e, pb = e > up ? e - up : up - e, pc = e > c ? e - c : c - e;
        v += pa <= pb && pa <= pc ? a : pb <= pc ? up : c;
        break;
    }
    default: break;
    }
    s->old[k] = (uint8_t)up; *p = (uint8_t)v;
    if (++s->rx < s->rowlen) return;
    png_row(s, s->inter ? ay[s->pass] + s->gcy * by[s->pass] : s->gcy);
    s->rx = -1; s->gcy++;                   // (gcy: the pass's row)
    s->done++; s->moved++;
    if (s->gcy == s->py) { s->gcy = 0; if (s->inter) { s->pass++; png_pass(s); } else s->pass = 7; }
}
static int png_in(pict_t *s) {              // the next byte of the IDAT chunks
    while (!s->chunk) {
        if (s->idat_end) { s->zover++; return 0; }
        const uint32_t n = be32(s, 4);      // (the last one's CRC, then the next one's length and name)
        if (have(s) < 12 || be32(s, 8) != 0x49444154u) { s->idat_end = true; return 0; }
        s->rd += 12; s->chunk = n;
    }
    if (s->rd == s->wr) { s->idat_end = true; return 0; }
    s->chunk--;
    return byte(s);
}
static uint32_t zget(pict_t *s, int n) {
    while (s->zcnt < n) { s->zbits |= (uint32_t)png_in(s) << s->zcnt; s->zcnt += 8; }
    const uint32_t v = s->zbits & ((1u << n) - 1);
    s->zbits >>= n; s->zcnt -= n;
    return v;
}
static bool zmake(zhuff_t *h, const uint8_t *len, int n) {
    uint16_t at[16], next[16]; int left = 1;
    memset(h->count, 0, sizeof h->count); memset(h->fast, 0, sizeof h->fast); memset(h->sym, 0, sizeof h->sym);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    at[0] = at[1] = 0; next[0] = 0;
    uint32_t c = 0;
    for (int l = 1; l < 16; l++) {
        left = left * 2 - h->count[l];
        if (left < 0) return false;
        c = (c + h->count[l - 1]) << 1; next[l] = (uint16_t)c;
        if (l < 15) at[l + 1] = (uint16_t)(at[l] + h->count[l]);
    }
    for (int i = 0; i < n; i++) if (len[i]) {
        const int l = len[i];
        h->sym[at[l]++] = (uint16_t)i;
        uint32_t k = next[l]++, r = 0;
        if (l > 9) continue;
        for (int j = 0; j < l; j++) { r = r << 1 | (k & 1); k >>= 1; }
        for (; r < 512; r += 1u << l) h->fast[r] = (uint16_t)(i << 4 | l);
    }
    return true;
}
static int zcode(pict_t *s, const zhuff_t *h) {
    while (s->zcnt < 15) { s->zbits |= (uint32_t)png_in(s) << s->zcnt; s->zcnt += 8; }
    const unsigned e = h->fast[s->zbits & 511];
    if (e) { s->zbits >>= e & 15; s->zcnt -= (int)(e & 15); return (int)(e >> 4); }
    int c = 0, first = 0, at = 0;
    for (int l = 1; l < 16; l++) {
        c |= (int)(s->zbits & 1); s->zbits >>= 1; s->zcnt--;
        const int n = h->count[l];
        if (c - n < first) return h->sym[at + (c - first)];
        at += n; first = (first + n) << 1; c <<= 1;
    }
    return -1;
}
static inline void zout(pict_t *s, int b) { s->win[s->wp++ & 32767] = (uint8_t)b; png_byte(s, b); }
enum { Z_HEAD, Z_BLOCK, Z_STORED, Z_CODES, Z_COPY, Z_END };
static uint32_t png_unpack(pict_t *s) {
    static const uint16_t lb[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t le[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const uint16_t db[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint32_t cost = 0;
    while (cost < 1000 && !late(s) && s->pass < 7) {
        if (!enough(s, 6 * MARGIN)) return cost;     // (chunks of one byte are allowed)
        if (s->zover > 4) s->zstep = Z_END;
        switch (s->zstep) {
        case Z_HEAD: { const uint32_t h = zget(s, 16); if ((h & 15) != 8 || h >> 13 & 1) { bad(s, PICT_WHY_FILE); return cost + 1; } s->zstep = Z_BLOCK; break; }
        case Z_BLOCK: {
            s->zlast = (int)zget(s, 1);
            const int t = (int)zget(s, 2);
            cost += 20;
            if (t == 0) { zget(s, s->zcnt & 7); s->zlen = (int)zget(s, 16); zget(s, 16); s->zstep = Z_STORED; }
            else if (t == 3) { s->zstep = Z_END; }
            else {
                uint8_t *const len = s->first;
                int nl = 288, nd = 30;
                if (t == 1) { for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8; memset(len + 288, 5, 30); }
                else {
                    nl = (int)zget(s, 5) + 257; nd = (int)zget(s, 5) + 1;
                    const int nc = (int)zget(s, 4) + 4;
                    memset(len, 0, 600);
                    for (int i = 0; i < nc; i++) len[order[i]] = (uint8_t)zget(s, 3);
                    if (nl > 286 || nd > 30 || !zmake(&s->zd, len, 19)) { s->zstep = Z_END; break; }
                    memset(len, 0, 19);
                    for (int i = 0; i < nl + nd;) {
                        const int c = zcode(s, &s->zd);
                        if (c < 0) { i = -1; s->zstep = Z_END; break; }
                        if (c < 16) { len[i++] = (uint8_t)c; continue; }
                        const int was = c == 16 && i ? len[i - 1] : 0;
                        int k = c == 16 ? 3 + (int)zget(s, 2) : c == 17 ? 3 + (int)zget(s, 3) : 11 + (int)zget(s, 7);
                        while (k-- && i < nl + nd) len[i++] = (uint8_t)was;
                    }
                    if (s->zstep == Z_END) break;
                    cost += 60;
                }
                if (!zmake(&s->zl, len, nl) || !zmake(&s->zd, len + nl, nd)) { s->zstep = Z_END; break; }
                cost += 60;
                s->zstep = Z_CODES;
            }
            break;
        }
        case Z_STORED:
            for (int i = 0; i < 256 && s->zlen; i++, s->zlen--) zout(s, (int)zget(s, 8));
            cost += 25;
            if (!s->zlen) s->zstep = s->zlast ? Z_END : Z_BLOCK;
            break;
        case Z_CODES:
            for (int i = 0; i < 64; i++) {
                const int c = zcode(s, &s->zl);
                if (c < 0 || s->zover > 4) { s->zstep = Z_END; break; }
                if (c < 256) { zout(s, c); cost++; continue; }
                if (c == 256) { s->zstep = s->zlast ? Z_END : Z_BLOCK; break; }
                if (c > 285) { s->zstep = Z_END; break; }
                int n = lb[c - 257] + (int)zget(s, le[c - 257]);
                const int k = zcode(s, &s->zd);
                if (k < 0 || k > 29) { s->zstep = Z_END; break; }
                const uint32_t dist = db[k] + zget(s, k < 2 ? 0 : (k >> 1) - 1);
                if (dist > s->wp) { s->zstep = Z_END; break; }
                cost += 1 + (uint32_t)n / 6;
                if (n > 32 && late(s)) i = 64;      // (thousands of dots from a few bytes)
                while (n--) zout(s, s->win[(s->wp - dist) & 32767]);
            }
            break;
        default: finish(s, true); return cost + 1;          // (it ends before the picture does)
        }
    }
    if (s->pass > 6) finish(s, false);
    return cost;
}
static uint32_t png(pict_t *s) {
    if (s->step) return png_unpack(s);
    // the parts before the picture
    if (!enough(s, 12 + 1024)) return 0;
    if (have(s) < 12) { bad(s, PICT_WHY_FILE); return 1; }
    const uint32_t n = be32(s, 0), name = be32(s, 4);
    if (name == 0x49484452u) {              // IHDR
        s->w = (int)be32(s, 8); s->h = (int)be32(s, 12); s->depth = peek(s, 16); s->ctype = peek(s, 17); s->inter = peek(s, 20) == 1;
        const int d = s->depth, t = s->ctype;
        if (s->w < 1 || s->h < 1) { bad(s, PICT_WHY_FILE); return 1; }
        if (s->w > MOST || s->h > MOST) { bad(s, PICT_WHY_SIZE); return 1; }
        if (!((t == 0 && (d == 1 || d == 2 || d == 4 || d == 8 || d == 16)) || (t == 3 && (d == 1 || d == 2 || d == 4 || d == 8)) || ((t == 2 || t == 4 || t == 6) && (d == 8 || d == 16)))) { bad(s, PICT_WHY_FILE); return 1; }
        for (int i = 0; i < 256; i++) { s->pal[i][0] = s->pal[i][1] = s->pal[i][2] = 0; s->pal[i][3] = 255; }
    } else if (!s->w) { bad(s, PICT_WHY_FILE); return 1; }
    else if (name == 0x504C5445u) { for (uint32_t i = 0; i < n / 3 && i < 256; i++) for (uint32_t k = 0; k < 3; k++) s->pal[i][k] = (uint8_t)peek(s, 8 + i * 3 + k); }
    else if (name == 0x74524E53u) {         // tRNS
        if (s->ctype == 3) for (uint32_t i = 0; i < n && i < 256; i++) s->pal[i][3] = (uint8_t)peek(s, 8 + i);
        else if (s->ctype == 0 || s->ctype == 2) { s->key = true; s->kr = (uint16_t)be16(s, 8); s->kg = (uint16_t)be16(s, 10); s->kb = (uint16_t)be16(s, 12); }
    } else if (name == 0x49454E44u) { bad(s, PICT_WHY_FILE); return 1; }
    else if (name == 0x49444154u) {         // IDAT: the picture
        s->bpp = png_len(s, 8) / 8; if (s->bpp < 1) s->bpp = 1;
        const uint32_t line = (uint32_t)png_len(s, s->w);
        s->win = take(s, 32768); s->row = take(s, line);
        if (!s->row || !place(s, 0)) { bad(s, PICT_WHY_SIZE); return 1; }
        s->pass = 0; s->gcy = 0;
        if (s->inter) { png_pass(s); s->all = 0; for (int p = 0; p < 7; p++) { if (s->w > ax[p] && s->h > ay[p]) s->all += (uint32_t)((s->h - ay[p] + by[p] - 1) / by[p]); } }
        else { s->rowlen = (int)line; s->px = s->w; s->py = s->h; memset(s->row, 0, line); s->rx = -1; }
        s->chunk = n; s->rd += 8; s->step = 1; s->zstep = Z_HEAD; s->zbits = 0; s->zcnt = 0; s->wp = 0;
        return 20;
    }
    if (n > 0x7FFFFFFFu) { bad(s, PICT_WHY_FILE); return 1; }
    pass(s, n + 12);
    return 20;
}

// ---------------------------------------------------------------- GIF
enum { G_NEXT = 1, G_OVER, G_DATA, G_END, G_WAIT };
// A part of the picture made white (there is nothing), or all of it copied: a job, in pieces (pict_task), and nothing goes on before it is done
enum { JOB_NONE, JOB_WHITE, JOB_KEEP, JOB_BACK };
static void job(pict_t *s, int what, int x0, int y0, int w, int h) {
    const int n = s->down;
    s->jx = (x0 + n - 1) / n; s->jy = (y0 + n - 1) / n;
    s->jx1 = (x0 + w + n - 1) / n; s->jy1 = (y0 + h + n - 1) / n;
    if (s->jx1 > s->pw) s->jx1 = s->pw;
    if (s->jy1 > s->ph) s->jy1 = s->ph;
    s->job = s->jx < s->jx1 && s->jy < s->jy1 ? (uint8_t)what : JOB_NONE;
}
static uint32_t job_do(pict_t *s) {
    const uint32_t n = (uint32_t)(s->jx1 - s->jx) * 3;
    while (s->jy < s->jy1 && !late(s)) {
        const uint32_t at = ((uint32_t)s->jy++ * (uint32_t)s->pw + (uint32_t)s->jx) * 3;
        if (s->job == JOB_WHITE) memset(s->pic + at, 255, n);
        else if (s->job == JOB_KEEP) memcpy(s->keep + at, s->pic + at, n);
        else memcpy(s->pic + at, s->keep + at, n);
    }
    if (s->jy >= s->jy1) s->job = JOB_NONE;
    return 1000;
}
static void gif_dot(pict_t *s, int c) {
    if (s->gcy >= s->gh) return;
    const int x = s->gx + s->gcx, y = s->gy + s->gcy, n = s->down;
    if (c != s->gtrans && x < s->w && y < s->h && (n == 1 || (x % n == 0 && y % n == 0))) { const uint8_t *const p = s->gpal[c]; dot(s, x / n, y / n, p[0], p[1], p[2]); }
    if (++s->gcx < s->gw) return;
    s->gcx = 0; s->done++;
    if (s->state != PICT_MOVES) s->moved++;
    if (!s->gi) { s->gcy++; return; }
    static const uint8_t go[5] = { 0, 8, 8, 4, 2 }, from[5] = { 0, 0, 4, 2, 1 };     // every 8th row, those between ...
    s->gcy += go[s->gi];
    while (s->gcy >= s->gh && s->gi < 4) s->gcy = from[++s->gi];
}
static int gif_in(pict_t *s) {              // the next byte of the picture's data (-1: no more)
    if (!s->gsub) {
        if (s->gdead) return -1;
        s->gsub = byte(s);
        if (!s->gsub) { s->gdead = true; return -1; }
    }
    if (s->rd == s->wr) { s->gdead = true; s->gsub = 0; return -1; }
    s->gsub--;
    return byte(s);
}
static bool gif_over(pict_t *s) {           // the rest of a part's pieces; false: they are still coming
    for (;;) {
        const uint32_t k = (uint32_t)s->gsub < have(s) ? (uint32_t)s->gsub : have(s);
        s->rd += k; s->gsub -= (int)k;
        if (s->gdead && !s->gsub) return true;
        if (!have(s)) { if (!s->all_sent) return false; s->gsub = 0; return s->gdead = true; }
        if (!s->gsub && !(s->gsub = byte(s))) return s->gdead = true;
    }
}
static void gif_palette(pict_t *s, uint8_t (*to)[3], int n) { for (int i = 0; i < n; i++) for (int k = 0; k < 3; k++) to[i][k] = (uint8_t)byte(s); }
static uint32_t gif(pict_t *s) {
    if (!s->step) {                         // its head
        if (!enough(s, 1024)) return 0;
        s->w = le16(s, 6); s->h = le16(s, 8); s->gred = peek(s, 10); s->rd += 13;
        if (have(s) < 8 || !s->w || !s->h) { bad(s, PICT_WHY_FILE); return 1; }
        if (s->w > MOST || s->h > MOST) { bad(s, PICT_WHY_SIZE); return 1; }
        s->lzw = take(s, 4096 * 4); s->stack = take(s, 4096 + 8);
        if (s->gred & 128) { s->gn = 2 << (s->gred & 7); for (int i = 0; i < s->gn; i++) for (int k = 0; k < 3; k++) s->pal[i][k] = (uint8_t)byte(s); }
        // All of the file and a second copy of the picture beside it, if there is room: then it can move
        const uint32_t size = (uint32_t)s->w * (uint32_t)s->h * 3 + 16, all = (s->size + 7) & ~7u;
        const uint32_t room = (uint32_t)(s->pool_end - s->pool), over = all > PICT_RING_SIZE ? all - PICT_RING_SIZE : 0;
        if (s->size && size < room && over + size <= room) {
            s->whole = 1; s->mask = 0xFFFFFFFFu;
            s->pool += over;
            if (over + 2 * size <= room) s->keep = take(s, size);
        }
        if (!place(s, 0)) return 1;
        s->clear = s->clear_to; job(s, JOB_WHITE, 0, 0, s->w, s->h);
        s->gtrans = -1; s->gdelay = 0; s->gdisp = 0; s->gframes = 0; s->loop_at = s->rd;
        s->step = G_NEXT;
        return 2000;
    }
    if (s->step == G_WAIT) {                // a moving one: until the next picture's time; and not while this one is being drawn
        if (s->paused || s->drawing || (int32_t)(us_now() - s->due) < 0) return 0;
        if (s->gdisp == 2) job(s, JOB_WHITE, s->gx, s->gy, s->gw, s->gh);
        else if (s->gdisp == 3 && s->keep) job(s, JOB_BACK, 0, 0, s->w, s->h);
        s->gtrans = -1; s->gdisp = 0; s->gdelay = 0;
        s->step = G_NEXT;
        return 100;
    }
    if (s->step == G_OVER) { if (!gif_over(s)) return 0; s->step = G_NEXT; }
    if (s->step == G_NEXT) {
        if (!enough(s, 1024)) return 0;
        const int b = have(s) ? byte(s) : ';';
        if (b == '!') {                     // more about the next one
            if (byte(s) == 0xF9 && peek(s, 0) == 4) {
                const int f = peek(s, 1);
                s->gdisp = f >> 2 & 7; s->gdelay = le16(s, 2); s->gtrans = f & 1 ? peek(s, 4) : -1;
            }
            s->gsub = 0; s->gdead = false; s->step = G_OVER;
            return 5;
        }
        if (b == ',') {
            s->gx = le16(s, 0); s->gy = le16(s, 2); s->gw = le16(s, 4); s->gh = le16(s, 6);
            const int f = peek(s, 8);
            s->rd += have(s) < 9 ? have(s) : 9;
            if (!s->gw || !s->gh) { bad(s, PICT_WHY_FILE); return 1; }
            for (int i = 0; i < 256; i++) for (int k = 0; k < 3; k++) s->gpal[i][k] = s->pal[i][k];
            if (f & 128) gif_palette(s, s->gpal, 2 << (f & 7));
            s->gi = f >> 6 & 1; s->gcx = s->gcy = 0;
            s->gmin = byte(s);
            if (s->gmin < 1 || s->gmin > 11) { bad(s, PICT_WHY_FILE); return 1; }
            s->gclear = 1 << s->gmin; s->gsize = s->gmin + 1; s->gnext = s->gclear + 2; s->gprev = -1; s->gsub = 0; s->gdead = false; s->zbits = 0; s->zcnt = 0;
            for (int i = 0; i < s->gclear; i++) { s->lzw[i].prev = 0xFFFF; s->lzw[i].last = (uint8_t)i; s->lzw[i].len = 0; }
            if (!s->gframes) { s->done = 0; s->all = (uint32_t)s->gh; }
            if (s->gdisp == 3 && s->keep) job(s, JOB_KEEP, 0, 0, s->w, s->h);
            s->step = G_DATA;
            return 50;
        }
        if (b != ';' && have(s)) return 1;  // (something that should not be there: over it)
        // its end
        if (!s->gframes) { bad(s, PICT_WHY_FILE); return 1; }
        if (s->gframes == 1 || !s->whole) { finish(s, false); return 1; }
        s->rd = s->loop_at; s->gloops++;    // again, from the first
        job(s, JOB_WHITE, 0, 0, s->w, s->h);
        s->gtrans = -1; s->gdisp = 0; s->gdelay = 0; s->gframes = 0;
        if (s->state != PICT_MOVES) s->state = PICT_MOVES;
        return 500;
    }
    if (s->step == G_END) {
        if (!gif_over(s) || !enough(s, 1)) return 0;
        const bool more = s->whole && have(s) && peek(s, 0) != ';';
        s->gframes++; s->moved++;
        if (!s->whole || (!more && s->gframes == 1)) { finish(s, s->gcy < s->gh); return 1; }
        s->state = PICT_MOVES;
        const uint32_t now = us_now(), d = (uint32_t)(s->gdelay < 2 ? 10 : s->gdelay) * 10000u;
        s->due = (now - s->due < 200000u && s->gframes + s->gloops > 1 ? s->due : now) + d;
        s->step = G_WAIT;
        return 1;
    }
    // the picture's codes
    uint32_t cost = 0;
    while (cost < 1000 && !late(s)) {
        if (!enough(s, 1024)) return cost;
        while (s->zcnt < s->gsize) {
            const int b = gif_in(s);
            if (b < 0) break;
            s->zbits |= (uint32_t)b << s->zcnt; s->zcnt += 8;
        }
        int c = s->gclear + 1;
        if (s->zcnt >= s->gsize) { c = (int)(s->zbits & ((1u << s->gsize) - 1)); s->zbits >>= s->gsize; s->zcnt -= s->gsize; }
        if (c == s->gclear) { s->gsize = s->gmin + 1; s->gnext = s->gclear + 2; s->gprev = -1; cost++; continue; }
        if (c == s->gclear + 1 || c > s->gnext || (s->gprev < 0 && c > s->gclear)) {           // the end of it
            s->step = G_END;
            return cost + 1;
        }
        // the string: from its end to its beginning
        int n = 0, k = c;
        if (c == s->gnext) { s->stack[n++] = s->gfirst; k = s->gprev; }      // (the one being made: the last one and its own first)
        while (n < 4096) { s->stack[n++] = s->lzw[k].last; if (s->lzw[k].prev == 0xFFFF) break; k = s->lzw[k].prev; }
        const uint8_t first = s->stack[n - 1];
        if (s->gprev >= 0 && s->gnext < 4096) {
            s->lzw[s->gnext].prev = (uint16_t)s->gprev; s->lzw[s->gnext].last = first;
            if (++s->gnext == 1 << s->gsize && s->gsize < 12) s->gsize++;
        }
        s->gfirst = first; s->gprev = c;
        cost += 2 + (uint32_t)n / 6;
        while (n) gif_dot(s, s->stack[--n]);
    }
    return cost;
}

// ---------------------------------------------------------------- BMP
static uint32_t bmp(pict_t *s) {
    if (!s->step) {
        if (!enough(s, 2048)) return 0;
        const uint32_t data = le32(s, 10), head = le32(s, 14);
        int32_t h; uint32_t pack = 0, n = 0;
        if (head == 12) { s->w = le16(s, 18); h = le16(s, 20); s->bbits = le16(s, 24); }
        else { s->w = (int32_t)le32(s, 18); h = (int32_t)le32(s, 22); s->bbits = le16(s, 28); pack = le32(s, 30); n = le32(s, 46); }
        s->bdown = h < 0;
        if (h == INT32_MIN || s->w < 1 || !h || head > 1024) { bad(s, PICT_WHY_FILE); return 1; }
        s->h = h < 0 ? -h : h;
        if (s->w > MOST || s->h > MOST) { bad(s, PICT_WHY_SIZE); return 1; }
        const int b = s->bbits;
        if ((b != 1 && b != 4 && b != 8 && b != 16 && b != 24 && b != 32) || (pack && pack != 3 && pack != 6) || (pack && b < 16)) { bad(s, PICT_WHY_SORT); return 1; }
        uint32_t at = 14 + head;
        s->bm[0] = b == 16 ? 0x7C00u : 0xFF0000u; s->bm[1] = b == 16 ? 0x3E0u : 0xFF00u; s->bm[2] = b == 16 ? 0x1Fu : 0xFFu;
        if (pack) { for (uint32_t i = 0; i < 3; i++) s->bm[i] = le32(s, 54 + i * 4); }
        for (int i = 0; i < 3; i++) if (!s->bm[i]) { bad(s, PICT_WHY_FILE); return 1; }
        if (b <= 8) {
            const uint32_t each = head == 12 ? 3 : 4;
            if (!n || n > 1u << b) n = 1u << b;
            for (uint32_t i = 0; i < n; i++, at += each) for (uint32_t k = 0; k < 3; k++) s->pal[i][k] = (uint8_t)peek(s, at + 2 - k);
        }
        if (!place(s, 0)) return 1;
        s->brow = 0; s->rx = 0;
        s->bpad = (4 - ((s->w * b + 7) / 8 & 3)) & 3;
        s->step = 1;
        pass(s, data);
        return 100;
    }
    uint32_t cost = 0;
    while (s->brow < s->h && cost < 1000 && !late(s)) {
        if (!enough(s, MARGIN)) return cost;
        if (!have(s)) { sum_out(s); finish(s, true); return cost + 1; }
        const int y = s->bdown ? s->brow : s->h - 1 - s->brow, b = s->bbits;
        if (!s->rx) row_begin(s, y);
        for (int n = 0; n < 256 && s->rx < s->w; n++) {
            int R, G, B;
            if (b <= 8) {
                const int per = 8 / b, k = s->rx % per;
                if (!k) s->filter = (uint8_t)byte(s);
                const uint8_t *const p = s->pal[s->filter >> (8 - b - k * b) & ((1 << b) - 1)];
                R = p[0]; G = p[1]; B = p[2];
            } else if (b == 24) { B = byte(s); G = byte(s); R = byte(s); }
            else {
                uint32_t v = (uint32_t)byte(s); v |= (uint32_t)byte(s) << 8;
                if (b == 32) { v |= (uint32_t)byte(s) << 16; v |= (uint32_t)byte(s) << 24; }
                int c[3];
                for (int i = 0; i < 3; i++) { const int sh = __builtin_ctz(s->bm[i]); const uint32_t top = s->bm[i] >> sh; c[i] = (int)((uint64_t)((v & s->bm[i]) >> sh) * 255u / top); }
                R = c[0]; G = c[1]; B = c[2];
            }
            if (s->down > 1) sum_dot(s, s->rx, R, G, B); else dot(s, s->rx, y, R, G, B);
            s->rx++;
        }
        cost += 60;
        if (s->rx == s->w) {
            for (int i = 0; i < s->bpad; i++) byte(s);
            s->rx = 0; s->brow++; s->done++; s->moved++;
            row_end(s, s->brow == s->h);
        }
    }
    if (s->brow == s->h) finish(s, false);
    return cost;
}

// ---------------------------------------------------------------- the drawing
// Smaller: each dot is the mean of the dots it covers. Larger: between the two nearest. Then to 5 bits with an 8 x 8 pattern.
#define LINES (1024 * 3 * 2)                // a row's numbers (8.8 bits); two of those, and a row's sums
static void across(const pict_t *s, int row, uint16_t *to) {    // that row of the picture as wide as the drawing has it
    const pict_draw_t *const d = &s->d;
    const uint8_t *const p = s->pic + ((d->sy + row) * s->pw + d->sx) * 3;
    const uint32_t step = ((uint32_t)d->sw << 16) / (uint32_t)d->dw;
    if (d->sw > d->dw) {
        const uint32_t over = (uint32_t)(0x100000000ull / (step >> 8));     // (one over the step, 8 bits after the point)
        uint32_t at = 0;
        for (int x = 0; x < d->dw; x++, at += step, to += 3) {
            const uint32_t e = at + step;
            uint32_t i = at >> 16, k = 256 - (at >> 8 & 255), left = (e >> 8) - (at >> 8), a = 0, b = 0, c = 0;
            const uint8_t *q = p + i * 3;
            while (left) {
                if (k > left) k = left;
                if (i < (uint32_t)d->sw) { a += q[0] * k; b += q[1] * k; c += q[2] * k; q += 3; i++; }
                else { a += q[-3] * k; b += q[-2] * k; c += q[-1] * k; }
                left -= k; k = 256;
            }
            a = (uint32_t)((uint64_t)a * over >> 24); b = (uint32_t)((uint64_t)b * over >> 24); c = (uint32_t)((uint64_t)c * over >> 24);
            to[0] = (uint16_t)(a > 65280 ? 65280 : a); to[1] = (uint16_t)(b > 65280 ? 65280 : b); to[2] = (uint16_t)(c > 65280 ? 65280 : c);
        }
        return;
    }
    int32_t at = (int32_t)(step / 2) - 0x8000;
    for (int x = 0; x < d->dw; x++, at += (int32_t)step, to += 3) {
        const int32_t v = at < 0 ? 0 : at;
        int i = v >> 16; uint32_t k = (uint32_t)v >> 8 & 255;
        if (i >= d->sw - 1) { i = d->sw - 1; k = 0; }
        const uint8_t *const q = p + i * 3, *const n = k ? q + 3 : q;
        for (int e = 0; e < 3; e++) to[e] = (uint16_t)(q[e] * (256 - k) + n[e] * k);
    }
}
static void out_row(const pict_t *s, int y, const uint32_t *a, uint32_t mul) {      // a row of the drawing; a: 3 numbers a dot (x mul >> 24 = 0 to 255 x 256), 0 none of it
    static const uint8_t bayer[8][8] = { { 0, 32, 8, 40, 2, 34, 10, 42 }, { 48, 16, 56, 24, 50, 18, 58, 26 }, { 12, 44, 4, 36, 14, 46, 6, 38 }, { 60, 28, 52, 20, 62, 30, 54, 22 },
        { 3, 35, 11, 43, 1, 33, 9, 41 }, { 51, 19, 59, 27, 49, 17, 57, 25 }, { 15, 47, 7, 39, 13, 45, 5, 37 }, { 63, 31, 55, 23, 61, 29, 53, 21 } };
    const pict_draw_t *const d = &s->d;
    const uint8_t *const bay = bayer[y & 7];
    const uint32_t line = 128u << ((d->mode + 1) / 2);
    uint8_t *const lo = d->lo + (uint32_t)y * line, *const hi = d->hi + (uint32_t)y * line;
    const int x0 = d->dx, x1 = d->dx + d->dw;
    for (int x = 0; x < d->w; x += 4) {
        uint32_t l = 0, h = 0;
        for (int i = 0; i < 4; i++) {
            const int u = x + i;
            uint32_t c = d->around;
            if (a && u >= x0 && u < x1) {
                const uint32_t *const p = a + (u - x0) * 3, t = bay[u & 7] * 1020u + 510u;      // (65280 / 64 a step)
                const uint32_t R = (uint32_t)((uint64_t)p[0] * mul >> 24) * 31u, G = (uint32_t)((uint64_t)p[1] * mul >> 24) * 31u, B = (uint32_t)((uint64_t)p[2] * mul >> 24) * 31u;
                const uint32_t r = (R + t) / 65280u, g = (G + t) / 65280u, b = (B + t) / 65280u;
                c = (g > 31 ? 31 : g) << 10 | (r > 31 ? 31 : r) << 5 | (b > 31 ? 31 : b);
            }
            l |= (c & 255) << i * 8; h |= (c >> 8) << i * 8;
        }
        *(volatile uint32_t *)(void *)(lo + x) = l; *(volatile uint32_t *)(void *)(hi + x) = h;
    }
}
static uint32_t draw_rows(pict_t *s) {
    const pict_draw_t *const d = &s->d;
    uint8_t *at = 0; uint32_t n = 0;        // the rows on their way: in SRAM, if there is any to be had (it is taken back at times)
    if (!place_lend(&at, &n, false) || n < LINES * 2 + LINES * 2) at = 0;
    if (!at) at = hal_card_private(PICT_LINES);
    if (s->dlent != place_lent) { s->dlent = place_lent; s->dhave[0] = s->dhave[1] = -1; }
    uint16_t *const line[2] = { (uint16_t *)(void *)at, (uint16_t *)(void *)(at + LINES) };
    uint32_t *const sum = (uint32_t *)(void *)(at + 2 * LINES);
    const uint32_t t0 = us_now(), step = ((uint32_t)d->sh << 16) / (uint32_t)d->dh;
    uint32_t cost = 0;
    while (s->dy < d->h && cost < 1200 && us_now() - t0 < 1200) {
        const int y = s->dy - d->dy;
        if (y < 0 || y >= d->dh) { out_row(s, s->dy++, 0, 0); cost += 5 + (uint32_t)d->w / 100; continue; }
        uint32_t mul = 1u << 24;
        if (d->sh > d->dh) {
            const uint32_t from = (uint32_t)y * step, to = from + step;
            uint32_t i = from >> 16, k = 256 - (from >> 8 & 255), left = (to >> 8) - (from >> 8);
            const uint32_t all = left;
            memset(sum, 0, (size_t)d->dw * 12);
            while (left) {
                if (k > left) k = left;
                const int r = i < (uint32_t)d->sh ? (int)i : d->sh - 1;
                if (s->dhave[r & 1] != r) { across(s, r, line[r & 1]); s->dhave[r & 1] = r; cost += 5 + (uint32_t)(d->sw + d->dw) / 25; }
                const uint16_t *const p = line[r & 1];
                for (int x = 0; x < d->dw * 3; x++) sum[x] += p[x] * k >> 8;
                left -= k; k = 256; i++;
            }
            mul = (uint32_t)((256ull << 24) / all);
        } else {
            int32_t v = (int32_t)((uint32_t)y * step + step / 2) - 0x8000;
            if (v < 0) v = 0;
            int r = v >> 16; uint32_t k = (uint32_t)v >> 8 & 255;
            if (r >= d->sh - 1) { r = d->sh - 1; k = 0; }
            for (int e = r; e <= r + (k != 0); e++) if (s->dhave[e & 1] != e) { across(s, e, line[e & 1]); s->dhave[e & 1] = e; cost += 5 + (uint32_t)(d->sw + d->dw) / 25; }
            const uint16_t *const p = line[r & 1], *const q = line[~r & 1];
            for (int x = 0; x < d->dw * 3; x++) sum[x] = k ? (p[x] * (256 - k) + q[x] * k) >> 8 : p[x];
        }
        out_row(s, s->dy++, sum, mul);
        cost += 5 + (uint32_t)d->w / 12;
    }
    if (s->dy >= d->h) { s->drawing = 0; s->n_draw++; v9990_touch(); }
    return cost;
}

// ---------------------------------------------------------------- the commands
int pict_open(uint32_t size) {
    if (hal_card_memory_size() < 0x800000u) return 0;
    prog_close(); film_close();
    pict_t *const s = P;
    memset(s, 0, sizeof *s);
    if (!++pict_num) pict_num = 1;
    s->num = pict_num; s->state = PICT_HEAD; s->size = size; s->mask = PICT_RING_SIZE - 1; s->turn = 1; s->down = 1; s->adobe = -1;
    s->pool = hal_card_private(POOL0); s->pool_end = hal_card_private(PICT_END);
    for (int i = 0; i < 4; i++) s->dc[i].top[17] = s->ac[i].top[17] = 0xFFFFFFFFu;     // (a damaged file may use a table it never sent)
    s->t_open = us_now();
    pict_on = 1;
    return s->num;
}
void pict_close(void) {
    if (!pict_on) return;
    pict_on = 0;
    hal_card_private_end();                 // (nothing of it comes out of the cache later, over someone else's)
}
uint8_t *pict_room(uint32_t *n) {
    pict_t *const s = P;
    if (!pict_on) { *n = 0; return 0; }
    if (s->state >= PICT_DONE && s->state != PICT_MOVES) { s->rd = s->wr; s->skip = 0; }        // (nothing more is wanted: over it)
    const uint32_t all = s->whole ? s->size > PICT_RING_SIZE ? s->size : PICT_RING_SIZE : PICT_RING_SIZE;
    const uint32_t at = s->wr & s->mask, room = s->whole ? all - (s->wr < all ? s->wr : all) : all - (s->wr - s->rd), to = all - at;
    *n = room < to ? room : to;
    return hal_card_private(PICT_RING) + at;
}
bool pict_wants(void) { return pict_on && (P->state < PICT_DONE || P->state == PICT_MOVES); }
void pict_put(uint32_t n) {
    pict_t *const s = P;
    s->wr += n;
    if (s->skip) { const uint32_t k = s->skip < have(s) ? s->skip : have(s); s->rd += k; s->skip -= k; }
}
bool pict_draw(const pict_draw_t *in) {
    static const uint16_t line[7] = { 0, 0, 256, 0, 512, 0, 1024 };
    pict_t *const s = P;
    pict_draw_t d = *in;
    if (!pict_on || d.mode < 2 || d.mode > 6 || d.mode & 1 || d.w < 4 || d.h < 1 || d.w > line[d.mode] || d.h > 1024 || !d.lo || !d.hi) return false;
    d.w = (d.w + 3) & ~3;
    if (!s->pic || (s->stored && s->step != J_MAKE)) d.dh = d.dw = 0;   // (nothing to see yet: all of it the colour round it)
    else if (d.dw < 1 || d.dh < 1 || d.dx < 0 || d.dy < 0 || d.dx + d.dw > d.w || d.dy + d.dh > d.h || d.sx < 0 || d.sy < 0 || d.sw < 1 || d.sh < 1
        || d.sx + d.sw > s->pw || d.sy + d.sh > s->ph) return false;
    s->d = d; s->dy = 0; s->dhave[0] = s->dhave[1] = -1; s->drawing = 1;
    return true;
}
void pict_ctrl(int what, uint32_t v) {
    (void)v;
    if (!pict_on) return;
    pict_t *const s = P;
    switch (what) {
    case 0: pict_close(); break;
    case 1: if (s->paused) s->due = us_now(); s->paused = 0; break;
    case 2: s->paused = 1; break;
    case 3: s->all_sent = 1; s->skip = 0; break;
    default: break;
    }
}
void pict_status(uint8_t o[20]) {
    memset(o, 0, 20);
    if (!pict_on) return;
    const pict_t *const s = P;
    uint32_t n; (void)pict_room(&n);
    const uint32_t room = (s->whole ? n : PICT_RING_SIZE - have(s)) >> 8;
    const uint16_t v[4] = { (uint16_t)s->w, (uint16_t)s->h, (uint16_t)s->pw, (uint16_t)s->ph };
    o[0] = s->num; o[1] = (uint8_t)(s->state | (s->drawing ? 128 : 0) | (s->paused ? 64 : 0));
    o[2] = (uint8_t)room; o[3] = (uint8_t)(room >> 8);
    for (int i = 0; i < 4; i++) { o[4 + i * 2] = (uint8_t)v[i]; o[5 + i * 2] = (uint8_t)(v[i] >> 8); }
    o[12] = s->kind; o[13] = s->moved;
    o[14] = (uint8_t)(s->all ? (s->done < s->all ? s->done : s->all) * 100u / s->all : 0);
    o[15] = s->why; o[16] = (uint8_t)s->gframes; o[17] = (uint8_t)(s->gframes >> 8);
}
static uint32_t kind(pict_t *s) {           // what is it?
    if (!enough(s, 16)) return 0;
    const uint32_t a = be32(s, 0);
    if (a >> 8 == 0xFFD8FFu) { s->kind = K_JPEG; s->rd += 2; }
    else if (a == 0x89504E47u && be32(s, 4) == 0x0D0A1A0Au) { s->kind = K_PNG; s->rd += 8; }
    else if (a == 0x47494638u) s->kind = K_GIF;
    else if (a >> 16 == 0x424Du && !le32(s, 6)) s->kind = K_BMP;
    else bad(s, PICT_WHY_KIND);
    return 1;
}
void pict_test(const uint8_t *file, uint32_t n) {
    if (!pict_open(n)) return;
    P->test = file; P->test_n = n;
}
static __attribute__((noinline)) void test_feed(pict_t *s) {
    uint32_t m, k = s->test_n - s->test_at;
    uint8_t *const to = pict_room(&m);
    if (k > m) k = m;
    if (k > 4096) k = 4096;
    memcpy(to, s->test + s->test_at, k);
    pict_put(k);
    if ((s->test_at += k) == s->test_n) { s->test = 0; pict_ctrl(3, 0); }
}
uint32_t pict_task(void) {
    pict_t *const s = P;
    if (s->test) test_feed(s);
    const uint32_t t0 = s->began = us_now();
    uint32_t c = 0;
    if (s->drawing && (s->state != PICT_MOVES || s->step == G_WAIT)) {      // (a moving one: not a half of the next)
        c = draw_rows(s);
        s->us_draw += us_now() - t0;
    } else if (s->clear != s->clear_to) {   // (in pieces: 900K take the card some 20 ms)
        const uint32_t left = (uint32_t)(s->clear_to - s->clear), n = left < 32768 ? left : 32768;
        memset(s->clear, 0, n); s->clear += n;
        return 700;
    } else if (s->job) c = job_do(s);
    else if (s->skip) return 0;           // (a part of the file that is passed over is still coming)
    else if (s->state == PICT_HEAD || s->state == PICT_BUSY || s->state == PICT_MOVES) {
        switch (s->kind) {
        case 0: c = kind(s); break;
        case K_JPEG: case K_JPEG_P: c = s->step == J_SCAN ? jpeg_scan(s) : s->step == J_MAKE ? jpeg_make(s) : jpeg_marker(s); break;
        case K_PNG: c = png(s); break;
        case K_GIF: c = gif(s); break;
        default: c = bmp(s); break;
        }
        s->us_dec += us_now() - t0;
    }
    const uint32_t d = us_now() - t0;
    if (d > s->us_max) s->us_max = d;
    return c;
}
void pict_stats(char *out, int n) {
    if (!pict_on) { snprintf(out, (size_t)n, "no picture\n"); return; }
    pict_t *const s = P;
    uint32_t a = 2166136261u, b = a;        // (to compare with the same on a PC: the picture kept, the drawing made last)
    if (s->state == PICT_DONE) for (int i = 0; i < s->pw * s->ph * 3; i++) a = (a ^ s->pic[i]) * 16777619u;
    if (s->n_draw && !s->drawing) for (int y = 0; y < s->d.h; y++) for (int x = 0; x < s->d.w; x++) { const uint32_t e = (uint32_t)y * (128u << ((s->d.mode + 1) / 2)) + (uint32_t)x; b = (b ^ s->d.lo[e] ^ (uint32_t)s->d.hi[e] << 8) * 16777619u; }
    snprintf(out, (size_t)n, "picture %u: sort %u state %u why %u, %d x %d kept as %d x %d, %lu of %lu rows, %d pictures\n"
             "%lu bytes of %lu; %lu us decoding, %lu drawing (%lu drawings); the longest piece %lu us; there after %lu ms; sums %08lx %08lx\n", s->num, s->kind, s->state, s->why, s->w, s->h, s->pw, s->ph,
             (unsigned long)s->done, (unsigned long)s->all, s->gframes, (unsigned long)s->rd, (unsigned long)s->wr, (unsigned long)s->us_dec, (unsigned long)s->us_draw, (unsigned long)s->n_draw, (unsigned long)s->us_max, (unsigned long)((s->t_done - s->t_open) / 1000u), (unsigned long)a, (unsigned long)b);
    s->us_max = 0;
}
