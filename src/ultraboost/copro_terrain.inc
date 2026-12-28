// copro_terrain.inc - a world too large for the card: ground and scenery streamed in by the CPC
// (part of copro.c, after copro_world2.inc). It knows no game.
//
// WT_*: a ground from heights, in tiles of 32 x 32 cells, at several levels: a level's cells are twice
// as wide as the last one's. The card draws rings of 16 x 16 cells round the eye, a level each, the
// finest inside. A ring's outer cells slide to the next level's shape (no crack, no jump). The ground is
// flat shaded: each triangle one colour, by the kind of land most of it is and the light on its slope,
// worked out once, when a cell comes into its ring; level cells of one colour are drawn in one piece.
// WT_DRAW b0, in BD16: a blended ground. Each ring has a map of colours, 4 x 4 a cell: the kinds round each
// place mixed, times the light on the slope there (the slope blended too, so no triangle shows), with a
// little grain. It is worked out when a cell comes into the ring, and drawn blended between its texels.
// WT_NEED tells the CPC which tile the eye needs next: it reads it (a disc, a memory card), puts it
// in card memory, and WT_TILE files it. `detail` levels more, finer, are made from the finest one's
// (the same shape, its kinds of land in smaller pieces).
//
// WS_*: scenery in blocks (up to 256 vertices, 128 faces), each at its own place and with its own
// range. WS_NEED tells the CPC which block to bring, WS_DRAW draws those in range.
//
// The eye (WT_EYE) is in units of 1/256: 32 bits, so a world can be thousands of km across.
// 16-bit places (W_VERTS) stay as they are: a block's are from its own origin.

#define WT_MEM   0x140000u                      // card memory: level l's 16 tiles at l x 160K, 10K each
#define WT_TILEB 10240u                         // a tile: 32 x 32 heights (2 each), 128 x 128 kinds (4 bits)
#define WT_LEVELS 7                             // levels in tiles; 8 with the made ones
#define WT_H 8                                  // half a ring's cells
#define WT_COL   0x258000u                      // after the tiles: 8 levels x 16 x 16 cells x 2, a colour a triangle
#define WT_MAP   0x2E0000u                      // (after the Z-buffer; &260000 on is the game's: its table of blocks) the colour maps: a level's 64 x 64 texels, 2 bytes each
#define WT_NONE 0xFFFFFFFFu
static struct {
    uint8_t nl, det, hs;                        // levels in tiles, finer ones made, heights x 2^-hs
    int c0;                                     // a cell of the finest tiles, in units
    int wx, wy;                                 // the world, in tiles of the finest level
    int32_t ex, ey, ez;                         // the eye x 256
    uint32_t key[WT_LEVELS][16];                // the tile in each place: tx | ty << 16
    int tx0[8], ty0[8];                         // each ring's colours: its first cell (colok: all made)
    uint8_t colok;
    bool smooth;                                // the colours are maps (WT_DRAW b0)
    uint32_t pal;                               // the palette's place
} wt;
static uint8_t wt_pal[16][8][4];                // kind, light, grain -> colour
static bool wt_have;                            // a palette is in


static inline uint32_t wt_hash(uint32_t x, uint32_t y) {
    uint32_t h = x * 0x9E3779B1u ^ y * 0x85EBCA77u;
    h ^= h >> 15; h *= 0xC2B2AE3Du; h ^= h >> 13;
    return h;
}
static inline int wt_shr(int v, int s) { return v >> s; }           // (rounds down)
static int wt_cells(int l, int w) { return ((w + (1 << l) - 1) >> l) * 32; }
static inline const uint8_t *wt_tile(int l, int i, int j) {         // the tile with cell i j of level l, or 0
    if (i < 0 || j < 0) return 0;
    const int tx = i >> 5, ty = j >> 5, p = (ty & 3) * 4 + (tx & 3);
    if (wt.key[l][p] != ((uint32_t)tx | (uint32_t)ty << 16)) return 0;
    return mem_ptr(WT_MEM + ((uint32_t)l * 16u + (uint32_t)p) * WT_TILEB);
}
static inline float wt_h(int l, int i, int j) {                     // a height (0 where there is none)
    const uint8_t *t = wt_tile(l, i, j);
    if (!t) return 0.f;
    const uint8_t *q = t + ((j & 31) * 32 + (i & 31)) * 2;
    return (float)(int16_t)(q[0] | q[1] << 8) * (1.f / (float)(1 << wt.hs));
}
static inline int wt_kind(int l, int u, int v) {                    // the kind of land at texel u v (4 a cell)
    const uint8_t *t = wt_tile(l, u >> 2, v >> 2);
    if (!t) return 0;
    const uint8_t b = t[2048 + (v & 127) * 64 + ((u & 127) >> 1)];
    return u & 1 ? b >> 4 : b & 15;
}
// the ground of level l at x y (cells and parts of one), on its two triangles
static float wt_tri(int l, int i, int j, float fx, float fy) {
    const float a = wt_h(l, i, j), d = wt_h(l, i + 1, j + 1);
    if (fx >= fy) { const float b = wt_h(l, i + 1, j); return a + (b - a) * fx + (d - b) * fy; }
    const float c = wt_h(l, i, j + 1);
    return a + (c - a) * fy + (d - c) * fx;
}
// a corner's height at level l (made levels: from the finest tiles')
static float wt_height(int l, int i, int j) {
    const int s = wt.det - l;
    if (s <= 0) return wt_h(-s, i, j);
    const float k = 1.f / (float)(1 << s);
    const int m = (1 << s) - 1;
    if (!((i | j) & m)) return wt_h(0, wt_shr(i, s), wt_shr(j, s));
    return wt_tri(0, wt_shr(i, s), wt_shr(j, s), (float)(i & m) * k, (float)(j & m) * k);
}
// the kind of land most of a triangle is: of level l's cell i j, below its diagonal (t 0) or above
static int wt_most(int l, int i, int j, int t) {
    const int s = wt.det - l;
    if (s >= 2) return wt_kind(0, i >> (s - 2), j >> (s - 2));       // (a texel or less)
    const int n = s == 1 ? 2 : 4, d = s > 0 ? 0 : -s;
    uint8_t c[16];
    memset(c, 0, sizeof c);
    int best = 0;
    for (int v = 0; v < n; v++)
        for (int u = 0; u < n; u++) {
            if (t ? u > v : u < v) continue;    // (the diagonal's texels: both)
            const int k = wt_kind(d, i * n + u, j * n + v);
            c[k] += 2;
            if (c[k] > c[best]) best = k;
        }
    return best;
}
// cells i0..i0+w-1, j0..j0+h-1 of level l: their triangles' colours
static void wt_make(int l, int i0, int j0, int w, int h) {
    const float g = 1.f / (float)(l >= wt.det ? wt.c0 << (l - wt.det) : wt.c0 >> (wt.det - l));
    uint8_t *const col = mem_ptr(WT_COL + (uint32_t)l * 512u);
    if (!col) return;
    copro_work.mem += (uint32_t)(w * h) * 2u;
    for (int j = j0; j < j0 + h; j++)
        for (int i = i0; i < i0 + w; i++) {
            const float a = wt_height(l, i, j), b = wt_height(l, i + 1, j), c = wt_height(l, i + 1, j + 1), d = wt_height(l, i, j + 1);
            for (int t = 0; t < 2; t++) {
                const float gx = (t ? c - d : b - a) * g, gy = (t ? d - a : c - b) * g;
                const float k = (w_sun[2] - gx * w_sun[0] - gy * w_sun[1]) / sqrtf(1.f + gx * gx + gy * gy);
                const int s = (int)(4.5f + (k - w_sun[2]) * 13.f), kind = wt_most(l, i, j, t);
                // (its shade of the kind's four: the same for both halves of a cell)
                col[(j & 15) * 32 + (i & 15) * 2 + t] = wt_pal[kind][s < 0 ? 0 : s > 7 ? 7 : s][wt_hash((uint32_t)i, (uint32_t)j + (uint32_t)l * 7919u) & 3];
            }
        }
    w_tm_evals += (uint32_t)(w * h);
}
// ---- the blended ground's colour maps
static float wt_noise(int x, int y) { return (float)(wt_hash((uint32_t)x, (uint32_t)y) & 255) * (1.f / 255.f) - 0.5f; }
static float wt_soft(int x, int y, int n) {     // noise with a value each 2^n, blended between: -0.5 to 0.5
    const int i = x >> n, j = y >> n, m = (1 << n) - 1;
    float u = (float)(x & m) / (float)(m + 1), v = (float)(y & m) / (float)(m + 1);
    u = u * u * (3.f - 2.f * u); v = v * v * (3.f - 2.f * v);
    const float a = wt_noise(i, j), b = wt_noise(i + 1, j), c = wt_noise(i, j + 1), d = wt_noise(i + 1, j + 1);
    return (a + (b - a) * u) * (1.f - v) + (c + (d - c) * u) * v;
}
static void wt_make16(int l, int i0, int j0, int w, int h) {
    const int s = wt.det > l ? wt.det - l : 0, d = wt.det > l ? 0 : l - wt.det;     // made s times finer than data level d
    const float g = 0.5f / (float)(wt.c0 << d), ks = 1.f / (float)(1 << s);
    uint16_t *const map = (uint16_t *)(void *)mem_ptr(WT_MAP + (uint32_t)l * 8192u);
    const uint8_t *const pq = mem_ptr(wt.pal + 512);
    if (!map || !pq) return;
    uint8_t rgb[16][4];                         // a kind's r g b, and how much grain it has
    memcpy(rgb, pq, sizeof rgb);
    if (texc_slot == 100) texc_slot = -1;
    copro_work.mem += (uint32_t)(w * h) * 32u;
    const float bend = 1.3f / (float)(1 << d);
    for (int j = j0; j < j0 + h; j++)
        for (int i = i0; i < i0 + w; i++) {
            const int di = wt_shr(i, s), dj = wt_shr(j, s);         // the data's cell
            // the slope at its corners, from the heights on both sides
            float z[4][4], gx[2][2], gy[2][2];
            for (int b = 0; b < 4; b++) for (int a = 0; a < 4; a++) z[b][a] = wt_h(d, di + a - 1, dj + b - 1);
            for (int b = 0; b < 2; b++) for (int a = 0; a < 2; a++) {
                gx[b][a] = (z[b + 1][a + 2] - z[b + 1][a]) * g; gy[b][a] = (z[b + 2][a + 1] - z[b][a + 1]) * g;
            }
            uint8_t kd[8][8];                   // the kinds round it: from texel ku kv of level d
            const int ku = wt_shr(i * 4, s) - 2, kv = wt_shr(j * 4, s) - 2;
            for (int b = 0; b < 8; b++) for (int a = 0; a < 8; a++) kd[b][a] = (uint8_t)wt_kind(d, ku + a, kv + b);
            uint16_t *q = map + (j & 15) * 4 * 64 + (i & 15) * 4;
            for (int b = 0; b < 4; b++, q += 64)
                for (int a = 0; a < 4; a++) {
                    const int U = i * 4 + a, V = j * 4 + b;
                    const int Uw = U << l, Vw = V << l;     // (in the finest level's texels: the same noise at each level)
                    // the place among the kinds, bent a little, so an edge is not a row of steps
                    float pu = (float)U * ks - (float)ku - 0.5f, pv = (float)V * ks - (float)kv - 0.5f;
                    if (d < 3) { pu += wt_soft(Uw, Vw, 3) * bend; pv += wt_soft(Uw + 9777, Vw + 3111, 3) * bend; }
                    const int iu = (int)pu, iv = (int)pv;
                    const float fu = pu - (float)iu, fv = pv - (float)iv;
                    // four texels each way (a smooth curve, no corners at the texels)
                    const float wu[4] = { (1 - fu) * (1 - fu) * (1 - fu) / 6, (3 * fu * fu * fu - 6 * fu * fu + 4) / 6, (-3 * fu * fu * fu + 3 * fu * fu + 3 * fu + 1) / 6, fu * fu * fu / 6 };
                    const float wv[4] = { (1 - fv) * (1 - fv) * (1 - fv) / 6, (3 * fv * fv * fv - 6 * fv * fv + 4) / 6, (-3 * fv * fv * fv + 3 * fv * fv + 3 * fv + 1) / 6, fv * fv * fv / 6 };
                    float c[4] = { 0, 0, 0, 0 }, built = 0;
                    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                        const int kx = iu + x - 1, ky = iv + y - 1;
                        const uint8_t *k = rgb[kd[ky < 0 ? 0 : ky > 7 ? 7 : ky][kx < 0 ? 0 : kx > 7 ? 7 : kx]];
                        const float f = wu[x] * wv[y];
                        for (int n = 0; n < 3; n++) c[n] += f * (float)k[n];
                        c[3] += f * (float)(k[3] & 127);
                        if (k[3] & 128) built += f;
                    }
                    const float su = ((float)(i - (di << s)) + (float)a * 0.25f) * ks, sv = ((float)(j - (dj << s)) + (float)b * 0.25f) * ks;
                    const float sx = (gx[0][0] + (gx[0][1] - gx[0][0]) * su) * (1 - sv) + (gx[1][0] + (gx[1][1] - gx[1][0]) * su) * sv;
                    const float sy = (gy[0][0] + (gy[0][1] - gy[0][0]) * su) * (1 - sv) + (gy[1][0] + (gy[1][1] - gy[1][0]) * su) * sv;
                    const float k = (w_sun[2] - sx * w_sun[0] - sy * w_sun[1]) / sqrtf(1.f + sx * sx + sy * sy);
                    float f = 1.f + (k - w_sun[2]) * 1.7f;
                    f = f < 0.45f ? 0.45f : f > 1.35f ? 1.35f : f;
                    // the grain: noise of four sizes, from this level's smallest up; the next level has three of them
                    float gr = 0;
                    static const float gw[4] = { .9f, 1.f, .9f, .4f };
                    for (int n = 0; n < 4; n++) gr += gw[n] * wt_soft(Uw + (l + n) * 50021, Vw + (l + n) * 30011, l + n);
                    gr *= c[3];
                    if (built > 0.06f && l < 3) {   // (kind b7: built on) roofs, light or red, and streets, in the finest levels
                        const float q = built * (l == 0 ? 1.f : l == 1 ? .7f : .4f), r = wt_noise(Uw + 31, Vw + 17) * 2.f * q;
                        c[0] += r * 46.f; c[1] += r * 32.f; c[2] += r * 28.f;
                        if (l < 2) {            // (each 2 km its own way round and its own blocks)
                            const uint32_t t = wt_hash((uint32_t)Uw >> 8, (uint32_t)Vw >> 8);
                            const int sn = (int)(t & 7) - 3, su2 = Uw * 8 + Vw * sn, sv2 = Vw * 8 - Uw * sn, bu = 80 + (int)(t >> 4 & 3) * 24, bv = 160 + (int)(t >> 6 & 3) * 32;
                            const int wd = 9 << l;
                            if (((su2 % bu) + bu) % bu < wd || ((sv2 % bv) + bv) % bv < wd)
                                for (int n = 0; n < 3; n++) c[n] += (158.f - (float)n * 2.f - c[n]) * q * .75f;
                        }
                    }
                    int o[3];
                    for (int n = 0; n < 3; n++) {
                        const float v = (c[n] * f + gr) * (31.f / 255.f) + 0.5f;
                        o[n] = v < 0 ? 0 : v > 31 ? 31 : (int)v;
                    }
                    q[a] = (uint16_t)(o[1] << 10 | o[0] << 5 | o[2]);
                }
        }
    w_tm_evals += (uint32_t)(w * h);
}
static int8_t wt_in[2];                         // the levels whose maps are in SRAM: the texture copy's 16K, a half each
static const uint16_t *wt_map(int l) {          // a level's map there (the next level's stays in the other half)
    uint8_t *const to = texc + (l & 1) * 8192;
    if (texc_slot != 100) {
        scope_off();
        texv_hi = 0;
        if (tx_base == texv) tx_base = 0;
        texc_slot = 100; wt_in[0] = wt_in[1] = -1;
    }
    if (wt_in[l & 1] != l) {
        const uint8_t *t = mem_ptr(WT_MAP + (uint32_t)l * 8192u);
        if (!t) return 0;
        hal_dma_copy32(to, t, 2048); hal_dma_wait();
        wt_in[l & 1] = (int8_t)l;
    }
    return (const uint16_t *)(const void *)to;
}
static inline int wt_c(int l) { return l >= wt.det ? wt.c0 << (l - wt.det) : wt.c0 >> (wt.det - l); }
static void wt_centre(int l, int *cx, int *cy) {                    // the ring's middle: an even cell, the nearest
    const int c2 = wt_c(l) * 2;
    const int64_t d = (int64_t)c2 * 256;
    int64_t a = (int64_t)wt.ex + d / 2, b = (int64_t)wt.ey + d / 2;
    a = a >= 0 ? a / d : -((-a + d - 1) / d); b = b >= 0 ? b / d : -((-b + d - 1) / d);
    *cx = (int)a * 2; *cy = (int)b * 2;
}
// every tile of data level l that cells cx-m..cx+m (and y) touch is here -> true; or the first that is not
static bool wt_covered(int l, int cx, int cy, int m, int *mx, int *my) {
    const int nx = wt_cells(l, wt.wx) >> 5, ny = wt_cells(l, wt.wy) >> 5;
    int best = 1 << 30;
    for (int ty = (cy - m) >> 5; ty <= (cy + m) >> 5; ty++)
        for (int tx = (cx - m) >> 5; tx <= (cx + m) >> 5; tx++) {
            if (tx < 0 || ty < 0 || tx >= nx || ty >= ny) continue;
            if (wt.key[l][(ty & 3) * 4 + (tx & 3)] == ((uint32_t)tx | (uint32_t)ty << 16)) continue;
            const int dx = tx * 32 + 16 - cx, dy = ty * 32 + 16 - cy, d = dx * dx + dy * dy;
            if (d < best) { best = d; if (mx) { *mx = tx; *my = ty; } }
        }
    return best == 1 << 30;
}
static float wt_ground(int32_t x, int32_t y, int *kind) {           // the ground at x y (x 256), on the finest tiles here
    for (int l = 0; l < wt.nl; l++) {
        const int64_t c = (int64_t)(wt.c0 << l) * 256;
        if (x < 0 || y < 0) break;
        const int i = (int)(x / c), j = (int)(y / c);
        if (!wt_tile(l, i, j) && i < wt_cells(l, wt.wx) && j < wt_cells(l, wt.wy)) continue;
        const float fx = (float)(x - i * c) / (float)c, fy = (float)(y - j * c) / (float)c;
        if (kind) *kind = wt_kind(l, i * 4 + (int)(fx * 4), j * 4 + (int)(fy * 4));
        return wt_tri(l, i, j, fx, fy);
    }
    if (kind) *kind = 0;
    return 0.f;
}
static bool wt_low(int l, float up) { return (float)wt_c(l) * (WT_H * 0.8f) >= up; }   // (level l is of use this high)
typedef struct { wv_t c; float x, y, z; uint8_t out; } wtv_t;
static void wt_draw(int flags) {
    if (!wt.nl || !wt_have) return;
    const bool smooth = (flags & 1) && fd_vram && fd_bpp == 16;
    w16_half = (flags & 2) != 0;
    if (smooth != wt.smooth) { wt.smooth = smooth; wt.colok = 0; }
    void (*const make)(int, int, int, int, int) = smooth ? wt_make16 : wt_make;
    const int top = wt.det + wt.nl - 1;
    int cx[8], cy[8], first = top + 1;
    for (int l = 0; l <= top; l++) wt_centre(l, &cx[l], &cy[l]);
    const float ez = (float)wt.ez / 256.f, up = ez - wt_ground(wt.ex, wt.ey, 0);
    // the levels drawn: from the widest down to the last whose tiles are here and that is of use
    for (int l = top; l >= 0; l--) {
        if (l >= wt.det ? !wt_covered(l - wt.det, cx[l], cy[l], WT_H + 1, 0, 0) : first > l + 1) break;
        if (l < top && !wt_low(l, up)) break;
        first = l;
    }
    if (first > top) return;
    // the rings' corners are from the eye here
    const float ox = wcam.ex, oy = wcam.ey, oz = wcam.ez;
    wcam.ex = wcam.ey = wcam.ez = 0;
    pg_cur = w_page();
    tp_far = 1.015f;
    wvw_lo = -1;
    wtv_t *const row = (wtv_t *)(void *)&w_work;                    // two rows of 17
    const float xr = (float)(vpx0 + vpw) - wcam.cx, xl = (float)vpx0 - wcam.cx;
    const float yb = (float)(vpy0 + vph) - wcam.cy, yt = (float)vpy0 - wcam.cy;
    for (int l = first; l <= top; l++) {
        const int X0 = cx[l] - WT_H, Y0 = cy[l] - WT_H;
        // its colours: the columns and rows new since the last picture
        if (!(wt.colok >> l & 1) || abs(X0 - wt.tx0[l]) >= WT_H * 2 || abs(Y0 - wt.ty0[l]) >= WT_H * 2) make(l, X0, Y0, WT_H * 2, WT_H * 2);
        else {
            const int dx = X0 - wt.tx0[l], dy = Y0 - wt.ty0[l];
            if (dx > 0) make(l, X0 + WT_H * 2 - dx, Y0, dx, WT_H * 2); else if (dx < 0) make(l, X0, Y0, -dx, WT_H * 2);
            if (dy > 0) make(l, X0, Y0 + WT_H * 2 - dy, WT_H * 2, dy); else if (dy < 0) make(l, X0, Y0, WT_H * 2, -dy);
        }
        wt.tx0[l] = X0; wt.ty0[l] = Y0; wt.colok |= (uint8_t)(1u << l);
    }
    for (int l = first; l <= top; l++) {
        const int c = wt_c(l), X0 = cx[l] - WT_H, Y0 = cy[l] - WT_H;
        // the hole: the finer ring's cells
        int hx0 = 1 << 30, hx1 = 0, hy0 = 0, hy1 = 0;
        if (l > first) { hx0 = (cx[l - 1] - WT_H) / 2; hx1 = hx0 + WT_H; hy0 = (cy[l - 1] - WT_H) / 2; hy1 = hy0 + WT_H; }
        // a blended ring goes on a cell under the finer one, a little farther: no gap shows where they meet
        const int ux0 = hx0, ux1 = hx1, uy0 = hy0, uy1 = hy1;
        if (smooth && l > first) { hx0++; hx1--; hy0++; hy1--; }
        const float rx0 = (float)((int64_t)X0 * c * 256 - wt.ex) / 256.f, ry0 = (float)((int64_t)Y0 * c * 256 - wt.ey) / 256.f;
        w16_far = 1024.f / (wcam.focal * (up > 2.f ? up : 2.f) * (float)c);     // (a dot's depth on the ground: z x z / (focal x height))
        wtv_t *A = row, *B = row + WT_H * 2 + 1;
        const bool slide = l < top && l >= wt.det;
        w16_ku = ((X0 * 4 - (X0 & 15) * 4) / 2 & 63) << 16; w16_kv = ((Y0 * 4 - (Y0 & 15) * 4) / 2 & 63) << 16;
        w16_eu = (int)(((float)((X0 & 15) * 4) - rx0 * 4.f / (float)c + 256.f) * 65536.f);
        w16_ev = (int)(((float)((Y0 & 15) * 4) - ry0 * 4.f / (float)c + 256.f) * 65536.f);
        for (int j = 0; j <= WT_H * 2; j++) {
            wtv_t *const q = B; B = A; A = q;                       // (A: this row; B: the last)
            const float y = ry0 + (float)(j * c);
            for (int i = 0; i <= WT_H * 2; i++) {
                wtv_t *v = &A[i];
                const int gi = X0 + i, gj = Y0 + j;
                v->x = rx0 + (float)(i * c); v->y = y;
                float h = wt_height(l, gi, gj);
                if (slide) {
                    const float ax = fabsf(v->x), ay = fabsf(v->y), a = ((ax > ay ? ax : ay) / (float)c - (WT_H - 4.f)) * (1.f / 3.f);
                    if (a > 0 && ((gi | gj) & 1)) {
                        const int di = gi & 1, dj = gj & 1;
                        const float e = 0.5f * (wt_height(l, gi - di, gj - dj) + wt_height(l, gi + di, gj + dj));
                        h += (e - h) * (a < 1 ? a : 1.f);
                    }
                }
                v->z = h - ez;
                w_view(v->x, v->y, v->z, &v->c);
                // (the last column's and row's texels are the next ring's: one short of them)
                v->c.u = (float)((X0 & 15) * 4 + (i == WT_H * 2 ? WT_H * 8 - 1 : i * 4)); v->c.v = (float)((Y0 & 15) * 4 + (j == WT_H * 2 ? WT_H * 8 - 1 : j * 4));
                const float fx = v->c.x * wcam.focal, fy = -v->c.y * wcam.focal, z = v->c.z;
                v->out = (uint8_t)((z < wcam.near_ ? 1 : 0) | (fx >= xr * z ? 2 : 0) | (fx < xl * z ? 4 : 0) | (fy >= yb * z ? 8 : 0)
                                   | (fy < yt * z ? 16 : 0) | (wcam.fog1 > wcam.fog0 && z > wcam.fog1 ? 32 : 0));
            }
            w_tm_verts += WT_H * 2 + 1;
            if (!j) continue;
            const int gj = Y0 + j - 1;
            uint8_t cols[32];                   // the row's colours, a cell's two triangles (its place wrapped)
            if (smooth) memset(cols, 0, 32);
            else {
            const uint8_t *const cs = mem_ptr(WT_COL + (uint32_t)l * 512u + (uint32_t)(gj & 15) * 32u);
            if (!cs) continue;
            get_run(cols, cs, 32);
            copro_work.mem += 32;
            }
            for (int i = 0; i < WT_H * 2; i++) {
                const int gi = X0 + i;
                if (gi >= hx0 && gi < hx1 && gj >= hy0 && gj < hy1) { i = hx1 - X0 - 1; continue; }
                // level cells of one colour, side by side: one piece
                int e = i + 1;
                const uint8_t *cl = cols + (gi & 15) * 2;
                const bool under = gi >= ux0 && gi < ux1 && gj >= uy0 && gj < uy1;
                const bool level = cl[0] == cl[1] && A[i].z == B[i].z && A[i + 1].z == B[i].z && B[i + 1].z == B[i].z;
                if (level)
                    while (e < WT_H * 2 && (gj < uy0 || gj >= uy1 || (X0 + e >= ux0 && X0 + e < ux1) == under) && !(X0 + e >= hx0 && X0 + e < hx1 && gj >= hy0 && gj < hy1) && A[e + 1].z == B[i].z && B[e + 1].z == B[i].z) {
                        const uint8_t *c2 = cols + ((X0 + e) & 15) * 2;
                        if (c2[0] != cl[0] || c2[1] != cl[0]) break;
                        e++;
                    }
                const wtv_t *p[4] = { &B[i], &B[e], &A[e], &A[i] };
                const bool flat = e > i + 1 || (cl[0] == cl[1] && A[i].z + B[i + 1].z == B[i].z + A[i + 1].z);
                i = e - 1;
                if (p[0]->out & p[1]->out & p[2]->out & p[3]->out) continue;
                for (int k = 0; k < (flat ? 1 : 2); k++) {
                    const wtv_t *a = p[0], *b = p[k + 1], *d = p[k + 2];
                    if (!flat && (a->out & b->out & d->out)) continue;
                    // from below: not seen
                    const float ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z, vx = d->x - a->x, vy = d->y - a->y, vz = d->z - a->z;
                    if ((uy * vz - uz * vy) * a->x + (uz * vx - ux * vz) * a->y + (ux * vy - uy * vx) * a->z >= 0) continue;
                    wv_t cv[4] = { a->c, b->c, d->c, p[3]->c };
                    if (level) {                // (a long piece laps a little over its neighbours' short edges: no gap between)
                        const float o = (float)c * (1.f / 48.f);
                        for (int n = 0; n < 4; n++) {
                            const float q = n < 2 ? -o : o, h = n == 0 || n == 3 ? -o : o;
                            cv[n].x += wcam.r[1] * q + wcam.r[0] * h; cv[n].y += wcam.u[1] * q + wcam.u[0] * h; cv[n].z += wcam.f[1] * q + wcam.f[0] * h;
                        }
                    }
                    w_tm_faces++;
                    if (smooth) { w16_map = wt_map(l); w16_map2 = l < top ? wt_map(l + 1) : 0; tp_far = under ? 1.045f : 1.015f; }
                    w_poly(cv, flat ? 4 : 3, -1, 0, cl[k]);
                    w16_map = 0;
                }
            }
        }
    }
    tp_far = 1.0f;
    w16_map2 = 0;
    pg_cur = -1;
    wcam.ex = ox; wcam.ey = oy; wcam.ez = oz;
}

// ---------------------------------------------------------------- scenery in blocks
// The table: 16 bytes a block: x y (4 each) z (2) radius (2: from its middle, units) range (2: units of
// 4) form (2: b0-3 its vertices are in units of 1/2^n;
// b4 flat on the ground, under what other blocks have there). A block as WS_PUT takes it: vertices n, faces n
// (2 each), then the vertices as W_VERTS and the faces as W_FACES (their corners from 0).
#define WS_SLOTS 32
#define WS_V 256u
#define WS_F 128u
static uint32_t ws_tab;                         // where the table is
static uint16_t ws_n, ws_scan;                  // its blocks; the next one looked at
static uint16_t ws_at[WS_SLOTS];                // the block in each slot (65535: none)
static uint8_t ws_nf[WS_SLOTS];
static uint32_t ws_pend;                        // (the slot kept for the block asked for)
typedef struct { int32_t x, y; int z, rad, range, form; } ws_t;
static bool ws_get(unsigned n, ws_t *b) {
    const uint8_t *q = n < ws_n ? mem_ptr(ws_tab + n * 16u) : 0;
    if (!q) return false;
    b->x = (int32_t)((uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24);
    b->y = (int32_t)((uint32_t)q[4] | (uint32_t)q[5] << 8 | (uint32_t)q[6] << 16 | (uint32_t)q[7] << 24);
    b->z = (int16_t)(q[8] | q[9] << 8); b->rad = q[10] | q[11] << 8; b->range = (q[12] | q[13] << 8) * 4; b->form = q[14] | q[15] << 8;
    return true;
}
static float ws_far(const ws_t *b) {            // how far it is, in ranges (1: at its range)
    const float dx = (float)(b->x - (wt.ex >> 8)), dy = (float)(b->y - (wt.ey >> 8));
    return sqrtf(dx * dx + dy * dy) / (float)(b->range > 0 ? b->range : 1);
}
// a block in range that is not here (256 looked at a call) -> its number, or 65535
static unsigned ws_need(void) {
    unsigned best = 65535; float bd = 1.0f;
    for (unsigned k = 0; k < 256 && k < ws_n; k++) {
        const unsigned n = ws_scan;
        ws_scan = (uint16_t)(ws_scan + 1u < ws_n ? ws_scan + 1u : 0u);
        ws_t b;
        if (!ws_get(n, &b)) continue;
        const float d = ws_far(&b);
        if (d >= bd) continue;
        bool in = false;
        for (int s = 0; s < WS_SLOTS; s++) if (ws_at[s] == n) in = true;
        if (!in) { best = n; bd = d; }
    }
    if (best == 65535) return best;
    int slot = -1; float sd = bd * 1.15f + 0.05f;   // an empty slot, or the block farthest past its range
    for (int s = 0; s < WS_SLOTS; s++) {
        ws_t b;
        if (ws_at[s] == 65535 || !ws_get(ws_at[s], &b)) { slot = s; break; }
        const float d = ws_far(&b);
        if (d > sd) { sd = d; slot = s; }
    }
    if (slot < 0) return 65535;
    ws_pend = (uint32_t)slot;
    return best;
}
static void ws_put(unsigned n, uint32_t at) {
    const uint8_t *h = mem_ptr(at);
    if (!h || n >= ws_n) return;
    const unsigned nv = h[0] | h[1] << 8, nf = h[2] | h[3] << 8, s = ws_pend % WS_SLOTS;
    if (nv > WS_V || nf > WS_F || at + 4 + nv * 6 + nf * WF_SIZE > 0x380000u) { flags |= COPRO_ST_OVF; return; }
    uint8_t *v = mem_ptr(WV_MEM + s * WS_V * 6u), *f = mem_ptr(WF_MEM + s * WS_F * WF_SIZE);
    if (!v || !f) return;
    memcpy(v, h + 4, nv * 6u);
    const uint8_t *q = h + 4 + nv * 6u;
    for (unsigned i = 0; i < nf; i++, q += WF_SIZE, f += WF_SIZE) {
        memcpy(f, q, WF_SIZE);
        for (int k = 0; k < 4; k++) {
            const unsigned c = q[2 * k] | q[2 * k + 1] << 8;
            if (c != 0xFFFF) { const unsigned d = c + s * WS_V; f[2 * k] = (uint8_t)d; f[2 * k + 1] = (uint8_t)(d >> 8); }
        }
    }
    ws_at[s] = (uint16_t)n; ws_nf[s] = (uint8_t)nf;
    copro_work.mem += nv * 6u + nf * WF_SIZE;
}
static void ws_from(const ws_t *b, float *o, float *k) {            // the eye from the block's origin, in its units
    *k = (float)(1 << (b->form & 15));
    o[0] = (float)((int64_t)wt.ex - (int64_t)b->x * 256) / 256.f * *k;
    o[1] = (float)((int64_t)wt.ey - (int64_t)b->y * 256) / 256.f * *k;
    o[2] = (float)(wt.ez - b->z * 256) / 256.f * *k;
}
static void ws_draw(void) {
    const float ox = wcam.ex, oy = wcam.ey, oz = wcam.ez, nr = wcam.near_, f0 = wcam.fog0, f1 = wcam.fog1;
    for (int s = 0; s < WS_SLOTS; s++) {
        ws_t b;
        if (ws_at[s] == 65535 || !ws_get(ws_at[s], &b) || ws_far(&b) > 1.0f) continue;
        float o[3], k;
        ws_from(&b, o, &k);
        wcam.ex = o[0]; wcam.ey = o[1]; wcam.ez = o[2];
        wv_t m;                                 // all of it off a side of the picture
        w_view(0, 0, 0, &m);
        const float r = (float)b.rad * k, hx = vpw * 0.5f / wcam.focal, hy = vph * 0.5f / wcam.focal;
        if (m.z < -r || fabsf(m.x) > m.z * hx + r * (1.f + hx) || fabsf(m.y) > m.z * hy + r * (1.f + hy)) continue;
        wcam.near_ = nr * k; wcam.fog0 = f0 * k; wcam.fog1 = f1 * k;
        tp_far = (b.form & 16 ? 1.007f : 1.f) / k;  // (b4: behind the other blocks, before the ground)
        w_draw((unsigned)s * WS_F, ws_nf[s]);
        wcam.near_ = nr; wcam.fog0 = f0; wcam.fog1 = f1;
    }
    tp_far = 1.f;
    wcam.ex = ox; wcam.ey = oy; wcam.ez = oz;
}
// the line from the eye to the eye + d (units x 16) hits a face of a block -> 1
static int ws_hit(float dx, float dy, float dz) {
    const float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (len <= 0) return 0;
    const float d[3] = { dx / len, dy / len, dz / len };
    for (int s = 0; s < WS_SLOTS; s++) {
        ws_t b;
        if (ws_at[s] == 65535 || !ws_get(ws_at[s], &b)) continue;
        float o[3], k;
        ws_from(&b, o, &k);
        const float r = (float)b.rad * k + len * k;
        if (fabsf(o[0]) > r || fabsf(o[1]) > r || fabsf(o[2]) > r) continue;
        const uint8_t *vm = mem_ptr(WV_MEM), *fm = mem_ptr(WF_MEM + (uint32_t)s * WS_F * WF_SIZE);
        if (!vm || !fm) continue;
        for (int i = 0; i < ws_nf[s]; i++, fm += WF_SIZE) {
            float v[4][3];
            const int n = fm[6] == 255 && fm[7] == 255 ? 3 : 4;
            for (int c = 0; c < n; c++) {
                const uint8_t *q = vm + (uint32_t)((fm[2 * c] | fm[2 * c + 1] << 8) & (WV_MAX - 1)) * 6u;
                for (int a = 0; a < 3; a++) v[c][a] = (float)(int16_t)(q[2 * a] | q[2 * a + 1] << 8);
            }
            w_tm_faces++;
            float t = w_ray_tri(o, d, v[0], v[1], v[2]);
            if (n == 4 && !(t >= 0 && t <= len * k)) t = w_ray_tri(o, d, v[0], v[2], v[3]);
            if (t >= 0 && t <= len * k) return 1;
        }
    }
    return 0;
}

static uint32_t wt_a24(void) { uint32_t v = a8(); v |= (uint32_t)a8() << 8; return v | (uint32_t)a8() << 16; }
static void wt_reset(void) {
    memset(&wt, 0, sizeof wt); memset(wt.key, 255, sizeof wt.key);
    wt_have = false; tp_far = 1.f;
    ws_n = ws_scan = 0; memset(ws_at, 255, sizeof ws_at);
}
static void wt_command(uint8_t op) {
    switch (op) {
    case CMD_WT_DEF: {
        const uint8_t nl = a8(), det = a8(); const int c0 = a16(); const uint8_t hs = a8(); const int wx = a16(), wy = a16();
        memset(&wt, 0, sizeof wt); memset(wt.key, 255, sizeof wt.key);
        if (nl < 1 || nl > WT_LEVELS || nl + det > 8 || c0 < 1 || hs > 8 || !wx || !wy || (c0 >> det) << det != c0) { flags |= COPRO_ST_OVF; break; }
        wt.nl = nl; wt.det = det; wt.c0 = c0; wt.hs = hs; wt.wx = wx; wt.wy = wy;
        break;
    }
    case CMD_WT_PALETTE: {
        wt.pal = wt_a24();
        const uint8_t *q = mem_ptr(wt.pal);
        if (q) { memcpy(wt_pal, q, sizeof wt_pal); wt_have = true; wt.colok = 0; copro_work.mem += 512; }
        break;
    }
    case CMD_WT_TILE: {
        const uint8_t l = a8(); const unsigned tx = a16(), ty = a16(); const uint32_t at = wt_a24();
        const bool sea = (l & 0x80) != 0;       // b7: no data, all of it 0
        const int d = l & 0x7F;
        if (d >= wt.nl || tx > 0x7FFF || ty > 0x7FFF) { flags |= COPRO_ST_OVF; break; }
        const unsigned p = (ty & 3) * 4 + (tx & 3);
        uint8_t *q = mem_ptr(WT_MEM + ((uint32_t)d * 16u + p) * WT_TILEB);
        const uint8_t *s = sea ? 0 : mem_ptr(at);
        if (!q || (!sea && (!s || at + WT_TILEB > 0x380000u))) { flags |= COPRO_ST_OVF; break; }
        if (sea) memset(q, 0, WT_TILEB); else memcpy(q, s, WT_TILEB);
        wt.key[d][p] = tx | ty << 16;
        copro_work.mem += WT_TILEB;
        // colours made while it was away: again (that level's, and the made ones from the finest)
        for (int k = d ? wt.det + d : 0; k <= wt.det + d; k++) {
            const int s2 = k < wt.det ? wt.det - k : 0;
            const int x0 = wt_shr(wt.tx0[k], s2) - 1, x1 = wt_shr(wt.tx0[k] + WT_H * 2, s2) + 1, y0 = wt_shr(wt.ty0[k], s2) - 1, y1 = wt_shr(wt.ty0[k] + WT_H * 2, s2) + 1;
            if (x1 >= (int)tx * 32 && x0 < (int)tx * 32 + 32 && y1 >= (int)ty * 32 && y0 < (int)ty * 32 + 32) wt.colok &= (uint8_t)~(1u << k);
        }
        break;
    }
    case CMD_WT_EYE: {                          // W_CAMERA's, and the eye finer and farther
        const int32_t x = s32(), y = s32(), z = s32();
        wt.ex = x; wt.ey = y; wt.ez = z;
        w_camera_rest();
        tp_far = 1.f;
        wcam.ex = (float)x / 256.f; wcam.ey = (float)y / 256.f; wcam.ez = (float)z / 256.f;
        break;
    }
    case CMD_W_ORIGIN: {
        const int32_t x = s32(), y = s32(), z = s32();
        const float k = (float)(1 << (a8() & 15)), o = k * tp_far;   // (from what it was)
        wcam.ex = (float)((int64_t)wt.ex - x) / 256.f * k; wcam.ey = (float)((int64_t)wt.ey - y) / 256.f * k; wcam.ez = (float)((int64_t)wt.ez - z) / 256.f * k;
        wcam.near_ *= o; wcam.fog0 *= o; wcam.fog1 *= o;
        tp_far = 1.f / k;
        break;
    }
    case CMD_WT_DRAW: { const int f = a8(); w_frame_slots(); wsf_prepare(); wt_draw(f); break; }
    case CMD_WT_NEED: {
        int l = 255, tx = 0, ty = 0;
        const float up = (float)wt.ez / 256.f - wt_ground(wt.ex, wt.ey, 0);
        for (int pass = 0; pass < 2 && l == 255; pass++)            // what is drawn now, then what comes next
            for (int d = wt.nl - 1; d >= 0; d--) {
                int cx, cy;
                if (d < wt.nl - 1 && !wt_low(wt.det + d, up * 0.8f)) break;
                wt_centre(wt.det + d, &cx, &cy);
                if (!wt_covered(d, cx, cy, WT_H + (pass ? 11 : 1), &tx, &ty)) { l = d; break; }
            }
        out_int(l, 1, false); out_int(tx, 2, false); out_int(ty, 2, false);
        break;
    }
    case CMD_WT_HEIGHT: {
        const int32_t x = s32(), y = s32();
        int k;
        const float h = wt_ground(x, y, &k);
        out_int((int64_t)lroundf(h * 16.f), 4, true); out_int(k, 1, false);
        break;
    }
    case CMD_WS_DEF:
        ws_tab = wt_a24(); ws_n = a16(); ws_scan = 0;
        memset(ws_at, 255, sizeof ws_at);
        if (!mem_ptr(ws_tab) || ws_tab + ws_n * 16u > 0x380000u) { ws_n = 0; flags |= COPRO_ST_OVF; }
        break;
    case CMD_WS_NEED: out_int((int64_t)ws_need(), 2, false); break;
    case CMD_WS_PUT: { const unsigned n = a16(); const uint32_t at = wt_a24(); ws_put(n, at); break; }
    case CMD_WS_DRAW: w_frame_slots(); wsf_prepare(); ws_draw(); break;
    case CMD_WS_HIT: { const float x = s16() / 16.f, y = s16() / 16.f, z = s16() / 16.f; out_int(ws_hit(x, y, z), 1, false); break; }
    }
}
