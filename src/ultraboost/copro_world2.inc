// copro_world2.inc - the 3D world, more (included by copro.c after the sky: it uses the world's
// own statics). Every command here is a general one:
//   textures: TEX_MIP (mipmaps made on the card), TEX_ANIM (a slot that cycles through slots),
//             TEX_SCROLL (a slot whose texels slide)
//   drawing:  W_SPRITEX (a billboard from part of a texture, any width and height), W_PLANE (a
//             textured floor or ceiling, bounded or not), W_SKYLAYER / W_SKYTEX (panoramas behind
//             everything, in layers, with see-through parts, drifting, sliding as the camera moves),
//             W_OPTIONS (haze worked out every 16 dots, not once a face), W_TINT (the picture
//             towards a colour), W_DECAL (marks stuck on walls), DRAW_MODE (2D drawing into the
//             hidden page only, not clipped to the 3D viewport)
//   the grid: MAP_DEF... (a grid of cells kept on the card: moving with sliding, sight, rays,
//             the way to a target cell for every cell), W_GRID / W_DRAWV (the world's faces filed
//             by cell, and only the cells that can be seen drawn)
//   things:   ACT_* (billboards that move, slide on the grid and animate themselves), PS_* (a
//             particle system), WG_* (groups of the world's vertices moved together: doors, lifts)
//   frames:   LIST_* (commands kept on the card and run again with one command)

// ---------------------------------------------------------------- mipmaps
// Each slot's smaller copies (halved each time, down to 4 dots across) at TEXM_MEM + slot x 8K:
// a texel of each 2 x 2, the colours averaged (see-through texels left out; see-through where
// most are). Made by TEX_MIP from the texture as it is then. A face takes the copy whose texels
// are about a dot apart on the screen.
#define TEXM_MEM 0x560000u
static uint8_t texm_n[TEXS_MAX];                // levels made (0: none)
static int16_t texm_key[TEXS_MAX];              // the see-through value used (-1 none)
#define MIPC_MAX 1376u                          // a 64 x 64 slot's levels (1024 + 256 + 64 + 16) in SRAM;
                                                // a bigger slot's are read from card memory
static UB_3D_DATA uint8_t mipc[MIPC_MAX] __attribute__((aligned(4)));
static int mipc_slot = -1;
static uint32_t texm_ofs(int slot, int l) {     // level l's offset in the slot's copies (l >= 1)
    uint32_t o = 0;
    for (int k = 1; k < l; k++) o += 1u << (texs_wl[slot] - k) << (texs_hl[slot] - k);
    return o;
}
static int texm_n_of(int slot) { return slot >= 0 && slot < TEXS_MAX ? texm_n[slot] : 0; }
static int texm_key_of(int slot) { return slot >= 0 && slot < TEXS_MAX ? texm_key[slot] : -1; }
static void texm_forget(int slot) { if (slot < 0) { memset(texm_n, 0, sizeof texm_n); mipc_slot = -1; } else { texm_n[slot] = 0; if (mipc_slot == slot) mipc_slot = -1; } }
static const uint8_t *texs_mip(int slot, int l) {
    if (l <= 0 || l > texm_n[slot]) return texs_fast(slot);
    if (mipc_slot != slot) {
        const uint32_t n = texm_ofs(slot, texm_n[slot] + 1);
        const uint8_t *src = mem_ptr(TEXM_MEM + (uint32_t)slot * 8192u);
        if (!src) return 0;
        if (n > MIPC_MAX) return src + texm_ofs(slot, l);   // (too big for SRAM: straight from card memory)
        get_run(mipc, src, (int)n);
        mipc_slot = slot;
    }
    return mipc + texm_ofs(slot, l);
}
static void bd8_rgb(unsigned c, int *r, int *g, int *b) { *g = (int)((c >> 5) & 7) * 255 / 7; *r = (int)((c >> 2) & 7) * 255 / 7; *b = (int)(c & 3) * 255 / 3; }
static unsigned rgb_bd8(int r, int g, int b) {
    int G = (g * 7 + 127) / 255, R = (r * 7 + 127) / 255, B = (b * 3 + 127) / 255;
    G = G < 0 ? 0 : G > 7 ? 7 : G; R = R < 0 ? 0 : R > 7 ? 7 : R; B = B < 0 ? 0 : B > 3 ? 3 : B;
    return (unsigned)(G << 5 | R << 2 | B);
}
// the nearest of the program's own colours (W_COLOURS) to r g b (0-31 each, x 8); key is not one of them
static unsigned c8_near(int r, int g, int b, int key) {
    int best = 1 << 30; unsigned at = 0;
    for (int i = 0; i < 256; i++) {
        if (i == key) continue;
        const int c = c8_pal[i], dg = g - (c >> 10 & 31) * 8, dr = r - (c >> 5 & 31) * 8, db = b - (c & 31) * 8, d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
        if (d < best) { best = d; at = (unsigned)i; }
    }
    return at;
}
static void tex_mip(int slot, int key) {
    if (slot < 0 || slot >= TEXS_MAX || texs_wl[slot] == 255) return;
    texm_forget(slot);
    const int wl = texs_wl[slot], hl = texs_hl[slot];
    int levels = 0;
    while (levels < 5 && wl - levels - 1 >= 2 && hl - levels - 1 >= 2) levels++;
    const uint8_t *prev = mem_ptr(TEXS_MEM + (uint32_t)slot * 16384u);
    uint8_t *const out = mem_ptr(TEXM_MEM + (uint32_t)slot * 8192u);
    if (!prev || !out) return;
    texm_n[slot] = (uint8_t)levels;             // (texm_ofs needs it set, not the copies)
    for (int l = 1; l <= levels; l++) {
        const int pw = 1 << (wl - l + 1), w = pw >> 1, h = 1 << (hl - l);
        uint8_t *const dst = out + texm_ofs(slot, l);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int r = 0, g = 0, b = 0, n = 0, k = 0;
                for (int j = 0; j < 4; j++) {
                    const unsigned c = prev[(2 * y + (j >> 1)) * pw + 2 * x + (j & 1)];
                    if ((int)c == key) { k++; continue; }
                    int cr, cg, cb;
                    if (c8_pal) { const int v = c8_pal[c]; cg = (v >> 10 & 31) * 8; cr = (v >> 5 & 31) * 8; cb = (v & 31) * 8; }
                    else bd8_rgb(c, &cr, &cg, &cb);
                    r += cr; g += cg; b += cb; n++;
                }
                dst[y * w + x] = (uint8_t)(k >= 2 || n == 0 ? (unsigned)key : c8_pal ? c8_near(r / n, g / n, b / n, key) : rgb_bd8(r / n, g / n, b / n));
            }
        prev = dst;
        copro_work.mem += (uint32_t)(w * h * (c8_pal ? 5 + 130 : 5));
    }
    texm_key[slot] = (int16_t)key;
    if (mipc_slot == slot) mipc_slot = -1;
}
// the level for texels `tex_per_dot` apart (in texels of the full texture) on the screen
static int mip_pick(int slot, float tex_per_dot) {
    if (slot < 0 || slot >= TEXS_MAX || !texm_n[slot] || tex_per_dot < 1.5f) return 0;
    int l = 0;
    while (l < texm_n[slot] && tex_per_dot >= 1.5f) { tex_per_dot *= 0.5f; l++; }
    return l;
}

// ---------------------------------------------------------------- animated and scrolling textures
static uint8_t tan_n[TEXS_MAX], tan_fps[TEXS_MAX];   // TEX_ANIM: slots slot..slot+n-1, fps
static int16_t tsc_du[TEXS_MAX], tsc_dv[TEXS_MAX];   // TEX_SCROLL: texels a second x 16
// (w_slot_now, w_su, w_sv: this frame's slot for each, and its texels' slide; in copro.c)
static uint64_t w_now_us(void) { return (uint64_t)hal_now_cycles() / 4u; }
static void w_frame_slots(void) {                // the slots' frame and slide now
    const double t = (double)w_now_us() * 1e-6;
    for (int s = 0; s < TEXS_MAX; s++) {
        w_slot_now[s] = (uint8_t)s;
        if (tan_n[s] > 1 && tan_fps[s]) {
            const unsigned f = (unsigned)(t * tan_fps[s]) % tan_n[s];
            if (s + (int)f < TEXS_MAX) w_slot_now[s] = (uint8_t)(s + f);
        }
        w_su[s] = tsc_du[s] ? (float)fmod(t * tsc_du[s] / 16.0, 1024.0) : 0.f;
        w_sv[s] = tsc_dv[s] ? (float)fmod(t * tsc_dv[s] / 16.0, 1024.0) : 0.f;
    }
}

// ---------------------------------------------------------------- haze every 16 dots
// W_OPTIONS b0: the haze worked out along each span (w_span picks a table every 16 dots by the
// depth there) instead of once a face; the face's own table then lights only
static UB_3D_DATA uint8_t wsf_tab[8][256];                  // the colours hazed by q/7 (q 0-7)
static int wsf_haze = -1;
static bool wsf_on;
static void wsf_prepare(void) {                  // (at a W_DRAW... when on): the table for this haze
    wsf_ftab = 0;
    if ((!wsf_on && !(c8_pal && fd_bpp == 16)) || !(wcam.fog1 > wcam.fog0)) return;   // (own colours: a table of BD8 numbers cannot haze them)
    if (wsf_haze != (int)wcam.haze) {
        for (int q = 0; q < 8; q++) for (int c = 0; c < 256; c++) wsf_tab[q][c] = (uint8_t)mix_bd8((unsigned)c, wcam.haze, q / 7.f);
        wsf_haze = (int)wcam.haze;
    }
    wsf_ftab = &wsf_tab[0][0];
    wsf_f0 = wcam.fog0; wsf_k = 7.999f / (wcam.fog1 - wcam.fog0);
}

// ---------------------------------------------------------------- W_SPRITEX
// a billboard from texels u0..u1, v0..v1 of slot (u1 < u0: mirrored), half-width hw and
// half-height hh, its middle at x y z
static void w_spritex(int slot, float x, float y, float z, float hw, float hh, int u0, int v0, int u1, int v1, int key, int flags) {
    if (slot >= TEXS_MAX) return;
    slot = w_slot_now[slot];
    if (texs_wl[slot] == 255) return;
    wv_t cc;
    w_view(x, y, z, &cc);
    const float big = hw > hh ? hw : hh;
    if (cc.z < 2.f * big) return;
    if ((flags & WF_FOG) && wcam.fog1 > wcam.fog0 && cc.z - big > wcam.fog1) return;   // all haze
    {                                           // off one side of the picture: nothing to draw
        const float r = big * wcam.focal, fx = cc.x * wcam.focal, fy = -cc.y * wcam.focal;
        if (fx - r >= ((float)(vpx0 + vpw) - wcam.cx) * cc.z || fx + r < ((float)vpx0 - wcam.cx) * cc.z
            || fy - r >= ((float)(vpy0 + vph) - wcam.cy) * cc.z || fy + r < ((float)vpy0 - wcam.cy) * cc.z) return;
    }
    w_tm_spr++;
    wv_t c[4];
    static const int8_t sx[4] = { -1, 1, 1, -1 }, sy[4] = { 1, 1, -1, -1 };
    const float uu0 = u0 + (u1 >= u0 ? 0.f : 0.99f), uu1 = u1 + (u1 >= u0 ? 0.99f : 0.f);
    for (int k = 0; k < 4; k++) {
        const float ox = sx[k] * hw, oy = sy[k] * hh;
        w_view(x + wcam.r[0] * ox + wcam.u[0] * oy, y + wcam.r[1] * ox + wcam.u[1] * oy, z + wcam.r[2] * ox + wcam.u[2] * oy, &c[k]);
        c[k].u = sx[k] > 0 ? uu1 : uu0; c[k].v = sy[k] > 0 ? (float)v0 : v1 + 0.99f;
    }
    float k = 1.f, f = 0.f;
    const float nrm[3] = { 0, 0, 1 };
    w_light(nrm, cc.z, flags & WF_FOG, &k, &f);
    const float span = (float)(u1 > u0 ? u1 - u0 + 1 : u0 - u1 + 1);
    pg_cur = w_page();
    tp_key = key;
    tp_mip = mip_pick(slot, span * cc.z / (2.f * hw * wcam.focal));
    if (tp_mip && key >= 0 && texm_key[slot] != key) tp_mip = 0;
    w_poly(c, 4, slot, w_lut(1.f, wsf_ftab ? 0.f : f), 0);
    tp_mip = 0;
    tp_key = -1;
    pg_cur = -1;
}

// ---------------------------------------------------------------- W_PLANE: floors and ceilings
// A level plane at height z: slot's texture (texel = scale/16 units, offset uo vo texels), or a
// colour (slot 255), lit (b0: by the sun), hazed (b1), within x0..x1, y0..y1 (x1 <= x0: all of it),
// through the Z-buffer. Each row of the screen meets the plane along a line: 1/depth and the
// texels over the depth go straight across the row, so each row is one span (w_span), as a
// face's. Rows a bounds edge crosses are cut where it does.
static void w_plane(float zp, int slot, int flags, float scale, float uo, float vo, float bx0, float by0, float bx1, float by1, unsigned colour) {
    const float h = zp - wcam.ez;
    if (fabsf(h) < 0.01f) return;
    const bool tex = slot < TEXS_MAX && texs_wl[slot = w_slot_now[slot]] != 255;
    const float s = scale > 0.01f ? scale : 1.f, is = 1.f / s;
    const bool bounded = bx1 > bx0 && by1 > by0;
    const float far = wcam.fog1 < 1e8f ? wcam.fog1 : 4096.f;
    const float nrm[3] = { 0, 0, h < 0 ? 1.f : -1.f };
    float k = 1.f, fdummy = 0.f;
    w_light(nrm, 0.f, flags & WF_SHADE, &k, &fdummy);
    if (tex) { uo += w_su[slot]; vo += w_sv[slot]; }
    const float ex = wcam.ex * is + uo, ey = wcam.ey * is + vo;   // the eye in texels (+ the offset)
    pg_cur = w_page();
    for (int y = vpy0; y < vpy0 + vph; y++) {
        const float b = (y + 0.5f - wcam.cy) / wcam.focal;
        // D(x) = f + r a - u b, a = (x + 0.5 - cx) / focal: each component a + c x
        float D0[3], D1[3];
        for (int i = 0; i < 3; i++) {
            D1[i] = wcam.r[i] / wcam.focal;
            D0[i] = wcam.f[i] - wcam.u[i] * b + wcam.r[i] * (0.5f - wcam.cx) / wcam.focal;
        }
        // where the plane is ahead (Dz the sign of h) and nearer than far: |Dz| >= |h| / far
        float xa = (float)vpx0, xb = (float)(vpx0 + vpw) - 1.f;
        const float sg = h > 0 ? 1.f : -1.f;
        // g(x) = sg Dz(x) - |h| / far >= 0
        #define W_CLIP(g0, g1) do { const float G0 = (g0), G1 = (g1);                       \
            if (fabsf(G1) < 1e-12f) { if (G0 < 0) xa = 1e9f; }                              \
            else { const float r = -G0 / G1; if (G1 > 0) { if (r > xa) xa = r; } else { if (r < xb) xb = r; } } } while (0)
        W_CLIP(sg * D0[2] - fabsf(h) / far, sg * D1[2]);
        if (bounded) {                          // X(x) - ex = h Dx / Dz: X >= x0 <=> sg (h Dx - (x0 - ex) Dz) >= 0
            W_CLIP(sg * (h * D0[0] - (bx0 - wcam.ex) * D0[2]), sg * (h * D1[0] - (bx0 - wcam.ex) * D1[2]));
            W_CLIP(-sg * (h * D0[0] - (bx1 - wcam.ex) * D0[2]), -sg * (h * D1[0] - (bx1 - wcam.ex) * D1[2]));
            W_CLIP(sg * (h * D0[1] - (by0 - wcam.ey) * D0[2]), sg * (h * D1[1] - (by0 - wcam.ey) * D1[2]));
            W_CLIP(-sg * (h * D0[1] - (by1 - wcam.ey) * D0[2]), -sg * (h * D1[1] - (by1 - wcam.ey) * D1[2]));
        }
        #undef W_CLIP
        int x0 = (int)ceilf(xa - 0.001f), x1 = (int)floorf(xb + 0.001f);
        if (x0 < vpx0) x0 = vpx0;
        if (x1 > vpx0 + vpw - 1) x1 = vpx0 + vpw - 1;
        if (x0 > x1) continue;
        // at dot x: depth t = h / Dz; w = t / 8 (w_span's), so 1/w = 8 Dz / h; texels over w: u/w =
        // (ex + Dx t / s) 8 Dz / h = ex (1/w) + 8 Dx / s
        const float kk = 8.f / h;
        const float ic = (D0[2] + D1[2] * x0) * kk, di = D1[2] * kk;
        const float uc = ex * ic + 8.f * (D0[0] + D1[0] * x0) * is, du = ex * di + 8.f * D1[0] * is;
        const float vc = ey * ic + 8.f * (D0[1] + D1[1] * x0) * is, dv = ey * di + 8.f * D1[1] * is;
        float f = 0.f;
        const float tmid = h / (D0[2] + D1[2] * (x0 + x1) * 0.5f);
        if ((flags & WF_FOG) && !wsf_ftab && wcam.fog1 > wcam.fog0) {
            f = (tmid - wcam.fog0) / (wcam.fog1 - wcam.fog0);
            f = f < 0 ? 0 : f > 1 ? 1 : f;
        }
        if (!zc_load(y, x0, x1 + 1)) continue;
        if (tex) {
            tp_mip = mip_pick(slot, tmid / (wcam.focal * s));
            const uint8_t *t = texs_mip(slot, tp_mip);
            if (!t) { tp_mip = 0; continue; }
            const int wl = texs_wl[slot] - tp_mip, hl = texs_hl[slot] - tp_mip;
            const float ms = 1.f / (float)(1 << tp_mip);
            w_span(y, x0, x1, ic, uc * ms, vc * ms, di, du * ms, dv * ms, t, wl, (1 << hl) - 1, (1 << wl) - 1, w_lut(k, f), 0);
            tp_mip = 0;
        } else {
            w_span(y, x0, x1, ic, 0, 0, di, 0, 0, 0, 0, 0, 0, 0, mix_bd8(shade_bd8(colour, k), wcam.haze, f));
        }
        w_tm_evals++;
    }
    pg_cur = -1;
}

// ---------------------------------------------------------------- the sky's panoramas
// W_SKYLAYER n: slot (its texture wrapped round the eye: `turn` texels a full turn, the row at
// the horizon `hor`, `vscale` texels from the horizon to 45 degrees up), drift (texels a second
// x 16), par (texels slid for each 256 units the camera moves to its right), flags b0 on, b1 key
// see-through, b2 the texture's top and bottom rows carried on above and below it. W_SKYTEX
// draws the layers that are on, 0 first, over the whole viewport (no Z): before the world.
#define SKYL_MAX 8
typedef struct { uint8_t slot, flags, key; uint16_t turn; int16_t hor, vscale, drift; int8_t par; } skyl_t;
static UB_3D_DATA skyl_t skyl[SKYL_MAX];
static void UB_HOT(sky_run)(int y, int x0, int x1, float u, float du, float v, float dv, const uint8_t *t, int wl, int hl, int key, bool clampv, uint8_t *run) {
    const int wm = (1 << wl) - 1, h = 1 << hl;
    int rs = -1;
    const int ya = y + PAGE_LINES * pg_cur;
    for (int x = x0; x <= x1; x++, u += du, v += dv) {
        int vi = (int)floorf(v);
        if (vi < 0 || vi >= h) {
            if (!clampv) { if (rs >= 0) { fd_run8(ya, rs, x - 1, run + rs); rs = -1; } continue; }
            vi = vi < 0 ? 0 : h - 1;
        }
        const unsigned c = t[(vi << wl) | ((int)u & wm)];
        if ((int)c == key) { if (rs >= 0) { fd_run8(ya, rs, x - 1, run + rs); rs = -1; } continue; }
        run[x] = (uint8_t)c;
        if (rs < 0) rs = x;
    }
    if (rs >= 0) fd_run8(ya, rs, x1, run + rs);
}
// b3, in BD16: blended between the texels; where some of the four are see-through, that much of the picture behind shows
static __attribute__((noinline)) void sky_run16(int y, int x0, int x1, float u, float du, float v, float dv, const uint8_t *t, int wl, int hl, int key, bool clampv) {
    const uint32_t *const e16 = e16_tab();
    uint16_t *const run = (uint16_t *)(void *)span_run - x0;
    const int wm = (1 << wl) - 1, h = 1 << hl, ya = y + PAGE_LINES * pg_cur;
    int us = (int)((u - 0.5f) * 1024.f), vs = (int)((v - 0.5f + 64.f) * 1024.f);
    const int dus = (int)(du * 1024.f), dvs = (int)(dv * 1024.f);
    const uint8_t *const dith = w16_dith[y & 3];
    int rs = -1, pu = -0x40000000, pv = 0, all = 0;
    bool same = false, on[4] = { false, false, false, false };
    uint32_t q[4] = { 0, 0, 0, 0 };
    for (int x = x0; x <= x1; x++, us += dus, vs += dvs) {
        const int cu = us >> 10, cv = vs >> 10;
        if (cu != pu || cv != pv) {             // the four texels, kept while the dots stay between them
            pu = cu; pv = cv;
            int v0 = cv - 64, v1 = v0 + 1;
            if (clampv) { v0 = v0 < 0 ? 0 : v0 > h - 1 ? h - 1 : v0; v1 = v1 < 0 ? 0 : v1 > h - 1 ? h - 1 : v1; }
            const int a = cu & wm, b = (a + 1) & wm;
            for (int n = 0; n < 4; n++) {
                const int r = n & 2 ? v1 : v0, c = r < 0 || r >= h ? -1 : t[(r << wl) | (n & 1 ? b : a)];
                on[n] = c >= 0 && c != key; q[n] = on[n] ? e16[c] : 0;
            }
            all = on[0] + on[1] + on[2] + on[3];
            same = all == 4 && q[0] == q[1] && q[0] == q[2] && q[0] == q[3];
        }
        if (!all) { if (rs >= 0) { fd_run16(ya, rs, x - 1, run + rs); rs = -1; } continue; }
        uint32_t e, in = 32;
        if (same) e = q[0] * 32u;
        else {
            const uint32_t fu = (uint32_t)us >> 5 & 31, fv = (uint32_t)vs >> 5 & 31, w3 = fu * fv >> 5;
            const uint32_t w0 = 32 - fu - fv + w3, w1 = fu - w3, w2 = fv - w3;
            e = q[0] * w0 + q[1] * w1 + q[2] * w2 + q[3] * w3;
            if (all != 4) in = (on[0] ? w0 : 0) + (on[1] ? w1 : 0) + (on[2] ? w2 : 0) + (on[3] ? w3 : 0);
        }
        if (!in) { if (rs >= 0) { fd_run16(ya, rs, x - 1, run + rs); rs = -1; } continue; }
        if (in < 32) { e += E16(fd_get(x, ya)) * (32 - in); copro_work.reads++; }
        e = (e + dith[x & 3] * E16_1) >> 5 & E16_MASK;
        run[x] = (uint16_t)(e | e >> 16);
        if (rs < 0) rs = x;
    }
    if (rs >= 0) fd_run16(ya, rs, x1, run + rs);
}
static void w_skytex(void) {
    pg_cur = w_page();
    const double t = (double)w_now_us() * 1e-6;
    uint8_t *const run = span_run;               // (indexed by x: the viewport is under 1024 across)
    for (int n = 0; n < SKYL_MAX; n++) {
        const skyl_t *L = &skyl[n];
        if (!(L->flags & 1) || L->slot >= TEXS_MAX) continue;
        const int slot = w_slot_now[L->slot];
        if (texs_wl[slot] == 255) continue;
        const uint8_t *tx = texs_fast(slot);
        if (!tx) continue;
        const int wl = texs_wl[slot], hl = texs_hl[slot];
        const float ku = L->turn / 6.28318531f;
        const float slide = (float)(fmod(t * L->drift / 16.0, 65536.0)) - (wcam.ex * wcam.r[0] + wcam.ey * wcam.r[1]) * L->par / 256.f;
        const int key = (L->flags & 2) ? L->key : -1;
        const int th = 1 << hl;
        for (int y = vpy0; y < vpy0 + vph; y++) {
            const float b = (y + 0.5f - wcam.cy) / wcam.focal;
            if (!(L->flags & 4)) {              // a row the band cannot reach (both ends above or below it): none
                float vv[2];
                for (int e = 0; e < 2; e++) {
                    const float a = ((e ? vpx0 + vpw : vpx0) + 0.5f - wcam.cx) / wcam.focal;
                    const float dx = wcam.f[0] + wcam.r[0] * a - wcam.u[0] * b, dy = wcam.f[1] + wcam.r[1] * a - wcam.u[1] * b;
                    const float dz = wcam.f[2] + wcam.r[2] * a - wcam.u[2] * b, hz = sqrtf(dx * dx + dy * dy);
                    vv[e] = L->hor - (hz > 1e-6f ? dz / hz : (dz > 0 ? 1e3f : -1e3f)) * L->vscale;
                }
                if ((vv[0] < -1.f && vv[1] < -1.f) || (vv[0] > th + 1.f && vv[1] > th + 1.f)) continue;
            }
            // the azimuth and the height's tangent, exact every 16 dots, straight between
            float ua = 0, va = 0;
            for (int x = vpx0; x < vpx0 + vpw; ) {
                const int xe = x + 16 < vpx0 + vpw ? x + 16 : vpx0 + vpw;
                float ue[2], ve[2];
                for (int e = (x == vpx0 ? 0 : 1); e < 2; e++) {   // (a block's start is the last one's end)
                    const float a = ((e ? xe : x) + 0.5f - wcam.cx) / wcam.focal;
                    const float dx = wcam.f[0] + wcam.r[0] * a - wcam.u[0] * b, dy = wcam.f[1] + wcam.r[1] * a - wcam.u[1] * b;
                    const float dz = wcam.f[2] + wcam.r[2] * a - wcam.u[2] * b;
                    const float hz = sqrtf(dx * dx + dy * dy);
                    ue[e] = atan2f(dy, dx) * ku + slide;
                    ve[e] = L->hor - (hz > 1e-6f ? dz / hz : (dz > 0 ? 1e3f : -1e3f)) * L->vscale;
                    w_tm_evals++;
                }
                if (x == vpx0) { ua = ue[0]; va = ve[0]; }
                float u1 = ue[1];                // (the azimuth's jump at a half turn taken out)
                const float half = L->turn * 0.5f;
                while (u1 - ua > half) u1 -= L->turn;
                while (u1 - ua < -half) u1 += L->turn;
                const float n1 = (float)(xe - x);
                if ((L->flags & 8) && fd_vram && fd_bpp == 16) sky_run16(y, x, xe - 1, ua + 65536.f, (u1 - ua) / n1, va, (ve[1] - va) / n1, tx, wl, hl, key, (L->flags & 4) != 0);
                else sky_run(y, x, xe - 1, ua + 65536.f, (u1 - ua) / n1, va, (ve[1] - va) / n1, tx, wl, hl, key, (L->flags & 4) != 0, run);
                copro_work.texels += (uint32_t)(xe - x);
                ua = u1; va = ve[1];
                x = xe;
            }
        }
    }
    pg_cur = -1;
}

// ---------------------------------------------------------------- W_TINT
// the viewport of the page being drawn towards colour c by a / 255
static void w_tint(unsigned c, int a) {
    if (a <= 0 || !fd_vram) return;
    if (fd_bpp == 16) {
        const uint32_t k = (uint32_t)(a * 32 + 128) >> 8, to = E16(c8_col(c)) * k;
        uint16_t *const t = (uint16_t *)(void *)span_run;
        const int pw = vpw < 512 ? vpw : 512;
        for (int y = vpy0; y < vpy0 + vph; y++) {
            const int yy = y + PAGE_LINES * w_page();
            for (int x = 0; x < pw; x++) {
                const uint32_t e = (E16(fd_get(vpx0 + x, yy)) * (32 - k) + to + w16_dith[y & 3][x & 3] * E16_1) >> 5 & E16_MASK;
                t[x] = (uint16_t)(e | e >> 16);
            }
            copro_work.reads += (uint32_t)pw;
            fd_run16(yy, vpx0, vpx0 + pw - 1, t);
        }
        return;
    }
    uint8_t lut[256];
    for (int i = 0; i < 256; i++) lut[i] = (uint8_t)mix_bd8((unsigned)i, c, a / 255.f);
    const int pg = w_page();
    uint8_t *const run = span_run;
    for (int y = vpy0; y < vpy0 + vph; y++) {
        const int yy = y + PAGE_LINES * pg;
        for (int x = vpx0; x < vpx0 + vpw; x++) run[x - vpx0] = lut[fd_get(x, yy)];
        copro_work.reads += (uint32_t)vpw;
        fd_run8(yy, vpx0, vpx0 + vpw - 1, run);
    }
}

// ---------------------------------------------------------------- decals
// W_DECAL: a square of slot's texture, half-size hs, at x y z facing along n (a wall's normal),
// lifted 1 unit off it, its key texels see-through; 32 at most, the oldest replaced. They are
// the world's last 32 faces (4064-4095) on its last 128 vertices (8064-8191): W_DRAW 4064,32
// draws them (W_DRAWV does, always)
#define DECAL_N 32
#define DECAL_F0 (WF_MAX - DECAL_N)
#define DECAL_V0 (WV_MAX - 4 * DECAL_N)
static uint8_t decal_next, decal_used;
static void w_decal(float x, float y, float z, float nx, float ny, float nz, float hs, int slot, int key) {
    const float l = sqrtf(nx * nx + ny * ny + nz * nz);
    if (l < 1e-3f) return;
    nx /= l; ny /= l; nz /= l;
    // two directions along the wall: across (level) and up
    float ax = -ny, ay = nx, az = 0;
    float al = sqrtf(ax * ax + ay * ay);
    if (al < 1e-3f) { ax = 1; ay = 0; al = 1; }  // (a floor or a ceiling)
    ax /= al; ay /= al;
    const float ux = ny * az - nz * ay, uy = nz * ax - nx * az, uz = nx * ay - ny * ax;
    const int d = decal_next;
    decal_next = (uint8_t)((decal_next + 1) % DECAL_N);
    if (decal_used < DECAL_N) decal_used++;
    const unsigned v0 = DECAL_V0 + 4u * d;
    static const int8_t sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
    for (int k = 0; k < 4; k++) {
        const float px = x + nx + (ax * sx[k] + ux * sy[k]) * hs, py = y + ny + (ay * sx[k] + uy * sy[k]) * hs, pz = z + nz + (az * sx[k] + uz * sy[k]) * hs;
        uint8_t *q = mem_ptr(WV_MEM + (v0 + k) * 6u);
        if (!q) return;
        const int16_t vv[3] = { (int16_t)lroundf(px), (int16_t)lroundf(py), (int16_t)lroundf(pz) };
        for (int i = 0; i < 3; i++) { q[2 * i] = (uint8_t)vv[i]; q[2 * i + 1] = (uint8_t)(vv[i] >> 8); }
    }
    uint8_t *f = mem_ptr(WF_MEM + (DECAL_F0 + d) * WF_SIZE);
    if (!f) return;
    const int w = slot < TEXS_MAX && texs_wl[slot] != 255 ? 1 << texs_wl[slot] : 1, h = slot < TEXS_MAX && texs_wl[slot] != 255 ? 1 << texs_hl[slot] : 1;
    for (int k = 0; k < 4; k++) { f[2 * k] = (uint8_t)(v0 + k); f[2 * k + 1] = (uint8_t)((v0 + k) >> 8); }
    f[8] = (uint8_t)key; f[9] = (uint8_t)slot; f[10] = WF_SHADE | WF_FOG | WF_KEY;
    f[11] = 0; f[12] = (uint8_t)(h > 255 ? 255 : h); f[13] = (uint8_t)(w > 255 ? 255 : w); f[14] = 0;
    copro_work.mem += 24 + WF_SIZE;
}

// ---------------------------------------------------------------- the grid map
// MAP_DEF: w x h cells (up to 64 x 64) of `cell` units, cell (0, 0)'s corner at ox oy. Each cell a
// byte (a code); MAP_KIND gives each code's kind: b0 solid (stops moving), b1 opaque (stops sight
// and rays). At MAP_DEF all cells are 0, code 0 open, every other code solid and opaque.
#define MAP_MAXW 64
static UB_3D_DATA uint8_t map_c[MAP_MAXW * MAP_MAXW];
static UB_3D_DATA uint8_t map_dist[MAP_MAXW * MAP_MAXW];   // MAP_FLOW: steps to the target (255: none)
static UB_3D_DATA uint8_t map_kind[256];
static int map_w, map_h;
static float map_cell = 64, map_ox, map_oy;
static int map_tx = -1, map_ty;                  // the flow's target cell
static void map_def(int w, int h, float cell, float ox, float oy) {
    map_w = w > MAP_MAXW ? MAP_MAXW : w; map_h = h > MAP_MAXW ? MAP_MAXW : h;
    map_cell = cell > 0 ? cell : 1; map_ox = ox; map_oy = oy;
    memset(map_c, 0, sizeof map_c);
    memset(map_dist, 255, sizeof map_dist);
    map_kind[0] = 0;
    for (int i = 1; i < 256; i++) map_kind[i] = 3;
    map_tx = -1;
}
static inline int map_at(int cx, int cy) { return (cx < 0 || cy < 0 || cx >= map_w || cy >= map_h) ? -1 : map_c[cy * MAP_MAXW + cx]; }
static inline bool map_solid(int cx, int cy) { const int c = map_at(cx, cy); return c < 0 || (map_kind[c] & 1); }
static inline bool map_opaque(int cx, int cy) { const int c = map_at(cx, cy); return c < 0 || (map_kind[c] & 2); }
static inline int map_cx(float x) { return (int)floorf((x - map_ox) / map_cell); }
static inline int map_cy(float y) { return (int)floorf((y - map_oy) / map_cell); }
// a square of half-size r at x y clear of solid cells?
static bool map_clear(float x, float y, float r) {
    const int a = map_cx(x - r), b = map_cx(x + r - 0.001f), c = map_cy(y - r), d = map_cy(y + r - 0.001f);
    for (int j = c; j <= d; j++) for (int i = a; i <= b; i++) if (map_solid(i, j)) return false;
    return true;
}
// move (x, y) by (dx, dy), each axis on its own where it is clear (sliding along walls), in
// steps of under half a cell -> bits b0 x stopped, b1 y stopped
static int map_move(float *x, float *y, float dx, float dy, float r) {
    const float m = fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy);
    int steps = (int)(m / (map_cell * 0.45f)) + 1;
    if (steps > 64) steps = 64;
    const float sx = dx / steps, sy = dy / steps;
    int hit = 0;
    for (int i = 0; i < steps; i++) {
        if (sx != 0 && !(hit & 1)) { if (map_clear(*x + sx, *y, r)) *x += sx; else hit |= 1; }
        if (sy != 0 && !(hit & 2)) { if (map_clear(*x, *y + sy, r)) *y += sy; else hit |= 2; }
    }
    return hit;
}
// along (x, y) + t (dx, dy) (of length 1) through the cells (a grid walk): the first opaque cell
// within maxd -> its distance (or -1), the cell, the side met (0 an x side, 1 a y side)
static float map_walk(float x, float y, float dx, float dy, float maxd, int *ocx, int *ocy, int *side) {
    int cx = map_cx(x), cy = map_cy(y);
    const float gx = (x - map_ox) / map_cell, gy = (y - map_oy) / map_cell;
    const int stx = dx > 0 ? 1 : -1, sty = dy > 0 ? 1 : -1;
    const float tdx = fabsf(dx) > 1e-9f ? map_cell / fabsf(dx) : 1e30f, tdy = fabsf(dy) > 1e-9f ? map_cell / fabsf(dy) : 1e30f;
    float tx = fabsf(dx) > 1e-9f ? ((stx > 0 ? (cx + 1 - gx) : (gx - cx)) * tdx) : 1e30f;
    float ty = fabsf(dy) > 1e-9f ? ((sty > 0 ? (cy + 1 - gy) : (gy - cy)) * tdy) : 1e30f;
    int sd = 0;
    for (int n = 0; n < 4 * MAP_MAXW; n++) {
        float t;
        if (tx < ty) { t = tx; tx += tdx; cx += stx; sd = 0; } else { t = ty; ty += tdy; cy += sty; sd = 1; }
        if (t > maxd) return -1.f;
        if (map_opaque(cx, cy)) { *ocx = cx; *ocy = cy; *side = sd; return t; }
    }
    return -1.f;
}
static bool map_sight(float x0, float y0, float x1, float y1) {
    const float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-3f) return true;
    int a, b, s;
    const float t = map_walk(x0, y0, dx / l, dy / l, l, &a, &b, &s);
    return t < 0;
}
// the steps from every open cell to the target's (four ways round, up to 254)
static void map_flow(int tx, int ty) {
    memset(map_dist, 255, sizeof map_dist);
    map_tx = tx; map_ty = ty;
    if (map_solid(tx, ty)) return;
    uint16_t *const q = (uint16_t *)copro_scratch();   // (the queue: 4096 x 2 of the texture copy's SRAM)
    int qh = 0, qt = 0;
    map_dist[ty * MAP_MAXW + tx] = 0;
    q[qt++] = (uint16_t)(ty * MAP_MAXW + tx);
    while (qh < qt) {
        const int c = q[qh++], cx = c % MAP_MAXW, cy = c / MAP_MAXW, d = map_dist[c];
        if (d >= 254) continue;
        static const int8_t ox[4] = { 1, -1, 0, 0 }, oy[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; k++) {
            const int nx = cx + ox[k], ny = cy + oy[k];
            if (map_solid(nx, ny)) continue;
            const int ni = ny * MAP_MAXW + nx;
            if (map_dist[ni] != 255) continue;
            map_dist[ni] = (uint8_t)(d + 1);
            q[qt++] = (uint16_t)ni;
        }
    }
}
static inline int map_d(int cx, int cy) { return (cx < 0 || cy < 0 || cx >= map_w || cy >= map_h) ? 255 : map_dist[cy * MAP_MAXW + cx]; }
// from (x, y): the angle (256 a turn) towards the next cell's middle on the way to the target, or
// towards the target itself in its cell; 255 none (no way, or no flow)
static int map_dir(float x, float y) {
    if (map_tx < 0) return 255;
    const int cx = map_cx(x), cy = map_cy(y), d = map_d(cx, cy);
    if (d == 255) return 255;
    int bx = cx, by = cy, bd = d;
    if (d == 0) { bx = map_tx; by = map_ty; }
    else {
        static const int8_t ox[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, oy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
        for (int k = 0; k < 8; k++) {
            const int nx = cx + ox[k], ny = cy + oy[k], nd = map_d(nx, ny);
            if (k >= 4 && (map_solid(cx + ox[k], cy) || map_solid(cx, cy + oy[k]))) continue;   // (no cutting a corner)
            if (nd < bd) { bd = nd; bx = nx; by = ny; }
        }
        if (bx == cx && by == cy) return 255;
    }
    const float tx = map_ox + (bx + 0.5f) * map_cell, ty = map_oy + (by + 0.5f) * map_cell;
    const float a = atan2f(ty - y, tx - x);
    return (int)lroundf(a * (256.f / 6.28318531f)) & 255;
}

// ---------------------------------------------------------------- actors: billboards that move
// ACT_SET n: slot (the first frame; nfr frames from it, fps a second), place x y z (its feet),
// velocity vx vy vz (units a second), half-size hs, flags b0 on, b1 key see-through, b2 hazed,
// b3 slides on the map (a square of half-size hs/2), b4 animated only while it moves, b5 the
// frames are in TEX_ANIM order of slots... (no: always slot..slot+nfr-1). ACT_DRAW moves them by
// the time since the last ACT_DRAW (at most 0.1 s) and draws them.
#define ACT_MAX 64
typedef struct { uint8_t on, slot, nfr, fps, flags, key, hit; float x, y, z, vx, vy, vz, hs, ft; } act_t;
static UB_3D_DATA act_t act[ACT_MAX];
static uint64_t act_last;
static float w_dt(uint64_t *last) {              // seconds since *last (0.1 at most), and now kept
    const uint64_t now = w_now_us();
    float dt = *last ? (float)(now - *last) * 1e-6f : 0.f;
    *last = now;
    return dt > 0.1f ? 0.1f : dt < 0 ? 0 : dt;
}
static void act_draw(void) {
    const float dt = w_dt(&act_last);
    for (int i = 0; i < ACT_MAX; i++) {
        act_t *a = &act[i];
        if (!a->on) continue;
        const bool moving = a->vx != 0 || a->vy != 0 || a->vz != 0;
        if (moving && dt > 0) {
            if ((a->flags & 8) && map_w) a->hit = (uint8_t)map_move(&a->x, &a->y, a->vx * dt, a->vy * dt, a->hs * 0.5f);
            else { a->x += a->vx * dt; a->y += a->vy * dt; a->hit = 0; }
            a->z += a->vz * dt;
        }
        if (a->nfr > 1 && a->fps && (moving || !(a->flags & 16))) a->ft += dt * a->fps;
        if (a->ft >= a->nfr) a->ft = fmodf(a->ft, (float)a->nfr);
        const int fr = a->nfr > 1 ? (int)a->ft : 0;
        if (a->slot + fr < TEXS_MAX) {
            const int s = w_slot_now[a->slot + fr];
            if (s < TEXS_MAX && texs_wl[s] != 255) {
                const int tw = 1 << texs_wl[s], th = 1 << texs_hl[s];
                w_spritex(a->slot + fr, a->x, a->y, a->z + a->hs, a->hs, a->hs, 0, 0, tw - 1, th - 1, (a->flags & 2) ? a->key : -1, (a->flags & 4) ? WF_FOG : 0);
            }
        }
    }
}

// ---------------------------------------------------------------- particles
// PS_EMIT: n particles from x y z, colour c, thrown at about `speed` x 2 units a second every way
// (upwards more), living life / 50 s, falling by grav x 4 units a second each second; PS_DRAW
// moves them by the time since the last PS_DRAW and draws them (squares facing the camera)
#define PS_MAX 96
typedef struct { float x, y, z, vx, vy, vz, life, g; uint8_t c, sz; } ps_t;
static UB_3D_DATA ps_t ps[PS_MAX];
static int ps_next;
static uint64_t ps_last;
static uint32_t ps_rng = 0x12345678u;
static float ps_rand(void) { ps_rng ^= ps_rng << 13; ps_rng ^= ps_rng >> 17; ps_rng ^= ps_rng << 5; return (ps_rng & 0xFFFF) / 32768.f - 1.f; }
static void ps_emit(float x, float y, float z, int n, unsigned c, float speed, float life, float grav, int sz) {
    for (int i = 0; i < n; i++) {
        ps_t *p = &ps[ps_next];
        ps_next = (ps_next + 1) % PS_MAX;
        float dx = ps_rand(), dy = ps_rand(), dz = ps_rand() * 0.5f + 0.6f;
        const float l = sqrtf(dx * dx + dy * dy + dz * dz) + 1e-6f, s = speed * (0.5f + 0.5f * fabsf(ps_rand()));
        p->x = x; p->y = y; p->z = z; p->vx = dx / l * s; p->vy = dy / l * s; p->vz = dz / l * s;
        p->life = life * (0.6f + 0.4f * fabsf(ps_rand())); p->g = grav; p->c = (uint8_t)c; p->sz = (uint8_t)(sz < 1 ? 1 : sz);
    }
}
static void ps_draw(void) {
    const float dt = w_dt(&ps_last);
    pg_cur = w_page();
    for (int i = 0; i < PS_MAX; i++) {
        ps_t *p = &ps[i];
        if (p->life <= 0) continue;
        p->life -= dt;
        p->vz -= p->g * dt;
        p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;
        if (p->z < 0) { p->z = 0; p->vz = -p->vz * 0.3f; p->vx *= 0.6f; p->vy *= 0.6f; }
        if (p->life > 0) w_part(p->x, p->y, p->z, p->sz * 0.5f, p->c);
    }
    pg_cur = -1;
}

// ---------------------------------------------------------------- groups of vertices
// WG_DEF g: vertices first..first+n-1 (as they are now) a group; WG_GO g: it slides towards an
// offset dx dy dz from there at `speed` units a second (moved at each W_DRAW / W_DRAWV / WG_GET)
#define WG_MAX 16
#define WG_MEM 0x5B0000u                         // card memory: each group's vertices as defined, g x 4K
typedef struct { uint16_t first, n; float ox, oy, oz, tx, ty, tz, speed; bool moving; } wg_t;
static UB_3D_DATA wg_t wg[WG_MAX];
static uint64_t wg_last;
static void wg_write(int g) {
    const wg_t *G = &wg[g];
    const uint8_t *base = mem_ptr(WG_MEM + (uint32_t)g * 4096u);
    if (!base) return;
    const int dx = (int)lroundf(G->ox), dy = (int)lroundf(G->oy), dz = (int)lroundf(G->oz);
    for (unsigned i = 0; i < G->n; i++) {
        uint8_t *q = mem_ptr(WV_MEM + (G->first + i) * 6u);
        if (!q) break;
        const int16_t v[3] = { (int16_t)((int16_t)(base[6 * i] | base[6 * i + 1] << 8) + dx), (int16_t)((int16_t)(base[6 * i + 2] | base[6 * i + 3] << 8) + dy),
                               (int16_t)((int16_t)(base[6 * i + 4] | base[6 * i + 5] << 8) + dz) };
        for (int k = 0; k < 3; k++) { q[2 * k] = (uint8_t)v[k]; q[2 * k + 1] = (uint8_t)(v[k] >> 8); }
    }
    copro_work.mem += G->n * 12u;
}
static void wg_step(void) {
    const float dt = w_dt(&wg_last);
    for (int g = 0; g < WG_MAX; g++) {
        wg_t *G = &wg[g];
        if (!G->moving || !G->n) continue;
        const float ex = G->tx - G->ox, ey = G->ty - G->oy, ez = G->tz - G->oz, l = sqrtf(ex * ex + ey * ey + ez * ez);
        const float s = G->speed * dt;
        if (l <= s || G->speed <= 0) { G->ox = G->tx; G->oy = G->ty; G->oz = G->tz; G->moving = false; }
        else { G->ox += ex / l * s; G->oy += ey / l * s; G->oz += ez / l * s; }
        wg_write(g);
    }
}

// ---------------------------------------------------------------- the faces filed by cell
// W_GRID first count: those faces filed by the map cell in front of each (its middle, a unit
// along its normal); faces off the map in a list of their own, always drawn. W_DRAWV maxd: the
// cells seen from the eye (rays across the view through the map, stopped by opaque cells or at
// maxd) and their neighbours, their faces drawn; then the decals.
#define GRID_MEM 0x5D0000u                       // card memory: the start of each cell's list (4096 x 2 + 2), then face numbers
static uint16_t grid_first, grid_count;
static bool grid_on;
static UB_3D_DATA uint8_t grid_seen[MAP_MAXW * MAP_MAXW / 8];
static void w_face_one(unsigned fi);
static void w_grid(unsigned first, unsigned count) {
    grid_on = false;
    if (!map_w || first >= WF_MAX) return;
    if (first + count > WF_MAX) count = WF_MAX - first;
    const int cells = MAP_MAXW * MAP_MAXW + 1;   // the last: off the map
    uint8_t *const head = mem_ptr(GRID_MEM);
    uint8_t *const list = mem_ptr(GRID_MEM + 2u * (cells + 1));
    if (!head || !list) return;
    uint16_t *const cnt = (uint16_t *)copro_scratch();       // (a count for each cell: the texture copy's SRAM)
    uint8_t *const cell_of = mem_ptr(GRID_MEM + 0x10000u);   // (a cell for each face: card memory)
    if (!cell_of) return;
    memset(cnt, 0, (MAP_MAXW * MAP_MAXW + 2) * sizeof(uint16_t));
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *fc = mem_ptr(WF_MEM + (first + i) * WF_SIZE);
        int c = cells - 1;
        if (fc) {
            const unsigned id[4] = { fc[0] | fc[1] << 8, fc[2] | fc[3] << 8, fc[4] | fc[5] << 8, fc[6] | fc[7] << 8 };
            if (id[0] != 0xFFFF) {
                const int n = id[3] == 0xFFFF ? 3 : 4;
                float p[4][3], m[3] = { 0, 0, 0 };
                bool ok = true;
                for (int k = 0; k < n; k++) {
                    const uint8_t *v = id[k] < WV_MAX ? mem_ptr(WV_MEM + id[k] * 6u) : 0;
                    if (!v) { ok = false; break; }
                    for (int j = 0; j < 3; j++) { p[k][j] = (int16_t)(v[2 * j] | v[2 * j + 1] << 8); m[j] += p[k][j] / n; }
                }
                if (ok) {
                    const float ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2];
                    const float vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1], vz = p[2][2] - p[0][2];
                    float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz;
                    const float l = sqrtf(nx * nx + ny * ny);
                    if (l > 1e-6f) { nx /= l; ny /= l; } else { nx = ny = 0; }
                    const int cx = map_cx(m[0] + nx * map_cell * 0.25f), cy = map_cy(m[1] + ny * map_cell * 0.25f);
                    if (cx >= 0 && cy >= 0 && cx < map_w && cy < map_h) c = cy * MAP_MAXW + cx;
                }
            }
        }
        cell_of[2 * i] = (uint8_t)c; cell_of[2 * i + 1] = (uint8_t)(c >> 8);
        cnt[c]++;
    }
    uint32_t at = 0;
    for (int c = 0; c < cells; c++) { head[2 * c] = (uint8_t)at; head[2 * c + 1] = (uint8_t)(at >> 8); at += cnt[c]; cnt[c] = 0; }
    head[2 * cells] = (uint8_t)at; head[2 * cells + 1] = (uint8_t)(at >> 8);
    for (unsigned i = 0; i < count; i++) {
        const int c = cell_of[2 * i] | cell_of[2 * i + 1] << 8;
        const uint32_t pos = (uint32_t)(head[2 * c] | head[2 * c + 1] << 8) + cnt[c]++;
        const unsigned f = first + i;
        list[2 * pos] = (uint8_t)f; list[2 * pos + 1] = (uint8_t)(f >> 8);
    }
    copro_mem_changed();
    grid_first = (uint16_t)first; grid_count = (uint16_t)count; grid_on = true;
    copro_work.mem += count * 40u;
}
static void grid_mark(int cx, int cy) {
    for (int j = cy - 1; j <= cy + 1; j++) for (int i = cx - 1; i <= cx + 1; i++)
        if (i >= 0 && j >= 0 && i < map_w && j < map_h) { const int c = j * MAP_MAXW + i; grid_seen[c >> 3] |= (uint8_t)(1u << (c & 7)); }
}
static void w_drawv(float maxd) {
    if (!grid_on) { return; }
    memset(grid_seen, 0, sizeof grid_seen);
    // rays across the view, every 4 dots, along the level (the camera's yaw)
    const float fx = wcam.f[0], fy = wcam.f[1], rx = wcam.r[0], ry = wcam.r[1];
    const float fl = sqrtf(fx * fx + fy * fy) + 1e-6f;
    grid_mark(map_cx(wcam.ex), map_cy(wcam.ey));
    for (int x = vpx0 - 8; x <= vpx0 + vpw + 8; x += 4) {
        const float a = (x + 0.5f - wcam.cx) / wcam.focal;
        float dx = fx / fl + rx * a, dy = fy / fl + ry * a;
        const float l = sqrtf(dx * dx + dy * dy);
        dx /= l; dy /= l;
        // walk the cells, each one passed marked (with its neighbours)
        int cx = map_cx(wcam.ex), cy = map_cy(wcam.ey);
        const float gx = (wcam.ex - map_ox) / map_cell, gy = (wcam.ey - map_oy) / map_cell;
        const int stx = dx > 0 ? 1 : -1, sty = dy > 0 ? 1 : -1;
        const float tdx = fabsf(dx) > 1e-9f ? map_cell / fabsf(dx) : 1e30f, tdy = fabsf(dy) > 1e-9f ? map_cell / fabsf(dy) : 1e30f;
        float tx = fabsf(dx) > 1e-9f ? ((stx > 0 ? (cx + 1 - gx) : (gx - cx)) * tdx) : 1e30f;
        float ty = fabsf(dy) > 1e-9f ? ((sty > 0 ? (cy + 1 - gy) : (gy - cy)) * tdy) : 1e30f;
        for (int n = 0; n < 4 * MAP_MAXW; n++) {
            float t;
            if (tx < ty) { t = tx; tx += tdx; cx += stx; } else { t = ty; ty += tdy; cy += sty; }
            if (t > maxd) break;
            grid_mark(cx, cy);
            if (map_opaque(cx, cy)) break;
            w_tm_evals++;
        }
    }
    pg_cur = w_page();
    wvw_lo = -1;
    const int cells = MAP_MAXW * MAP_MAXW + 1;
    const uint8_t *head = mem_ptr(GRID_MEM), *list = mem_ptr(GRID_MEM + 2u * (cells + 1));
    if (head && list) {
        uint8_t hb[2 * (MAP_MAXW + 1)];
        for (int cy = 0; cy <= map_h; cy++) {
            const int c0 = cy < map_h ? cy * MAP_MAXW : cells - 1;
            const int nc = cy < map_h ? map_w : 1;
            get_run(hb, head + 2 * c0, 2 * (nc + 1));
            for (int i = 0; i < nc; i++) {
                const int c = c0 + i;
                if (cy < map_h && !(grid_seen[c >> 3] >> (c & 7) & 1)) continue;
                const unsigned a = (unsigned)(hb[2 * i] | hb[2 * i + 1] << 8), b = (unsigned)(hb[2 * i + 2] | hb[2 * i + 3] << 8);
                for (unsigned k = a; k < b; k++) w_face_one((unsigned)(list[2 * k] | list[2 * k + 1] << 8));
            }
        }
    }
    pg_cur = -1;
    if (decal_used) w_draw(DECAL_F0, DECAL_N);
}

// ---------------------------------------------------------------- frame lists
// LIST_BEGIN id (0-15): the commands after it are kept, not run, until LIST_END; LIST_RUN id
// runs them; LIST_POKE id offset n bytes changes n bytes of the list (its commands one after
// another as sent: the command, then its operands).
#define LIST_MAX 16
#define LIST_SIZE 8192u
#define LIST_MEM 0x5E0000u                       // card memory: list n at n x 8K: entries op len(2) operands
static uint16_t list_len[LIST_MAX];
static int list_rec = -1;                        // the list being recorded, or -1
static bool list_running;
// (arg_src: when not 0, the operands are read from there, not cmdq; see a8)

static void w2_reset(void) {
    texm_forget(-1);
    memset(tan_n, 0, sizeof tan_n); memset(tan_fps, 0, sizeof tan_fps);
    memset(tsc_du, 0, sizeof tsc_du); memset(tsc_dv, 0, sizeof tsc_dv);
    for (int s = 0; s < TEXS_MAX; s++) { w_slot_now[s] = (uint8_t)s; texm_key[s] = -1; }
    wsf_on = false; wsf_ftab = 0; c8_opt = false; c8_on = c8_set;
    c8_pal = 0;
    decal_next = decal_used = 0;
    map_w = map_h = 0; map_tx = -1;
    act_last = ps_last = wg_last = 0;           // (and the 3D part's own: copro_reset_3d)
    grid_on = false;
    memset(list_len, 0, sizeof list_len); list_rec = -1;
    d2_mode = 0;
}
