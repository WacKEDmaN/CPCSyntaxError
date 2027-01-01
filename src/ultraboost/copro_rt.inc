// copro_rt.inc - the raytracer (included by copro.c): Paul Heckbert's "business card raytracer"
// as FTB made it readable and gave it colours (raytracer.h of the STM32 LCD demo): spheres of
// materials (a colour and a reflectivity) over a red and white chequered floor under a purple
// sky, one light with soft shadows (the light's place jittered a little each ray), Lambert and
// specular light, reflections three deep, `rays` rays a dot (jittered: antialiasing). Run as a
// job (copro_task: a band of rows at a time, the picture growing as it is traced), timed by the
// card's own clock; RT_STATUS is answered between bands. Each dot's colour is dithered (4 x 4,
// ordered) into the V9990's 256 (G3 R3 B2).
static const uint8_t rt_bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
#define RT_SPH 16
#define RT_MAT 8
typedef struct { float x, y, z, r; uint8_t m; } rt_sph_t;
// The spheres and materials are kept in card memory (rt_kept: the default ones put there when first asked for), and
// brought into the Z cache's SRAM, idle in the job, by rt_start: there from byte 768 (the inks' colours at 1792)
typedef struct { rt_sph_t sph[RT_SPH]; float mat[RT_MAT][4]; } rt_things_t;
#define RT_MEM 0x65F000u                        // card memory: rt_things_t (copro_scene.inc's 64K has it at its end)
static rt_things_t *rt_kept(void);
#define rt_run ((rt_things_t *)(void *)((uint8_t *)zc_buf + 768))
#define rt_sph rt_run->sph
#define rt_mat rt_run->mat
static float rt_cam[3], rt_tgt[3], rt_fov, rt_lt[3], rt_soft, rt_amb;
static int rt_y = -1;                           // the job: the next row (-1: none)
static int rt_x0, rt_y0, rt_w, rt_h, rt_rays = 1, rt_step = 1, rt_end;     // (rt_end: the row to stop before)
static uint64_t rt_t0, rt_us;                   // its start (us), and its time when it finished
static uint32_t rt_tests, rt_band_tests;        // sphere tests (all; the last band's): the timing model
static int rt_rows_done;
static uint8_t rngA, rngB, rngC, rngX;
static float rt_right[3], rt_up[3], rt_fwd[3], rt_pix, rt_xs = 1.0f;
// RT_TARGET: 0 the V9990, 1-3 the CPC canvas in mode 0-2, 4-6 both (traced at the V9990's size, the
// canvas taking the colour nearest each of its dots); RT_PALETTE: each mode's inks (the firmware's
// colour numbers 0-26) the canvas dots are dithered to
static uint8_t rt_target;
static uint8_t rs_on;                           // copro_scene.inc: b0 a scene is there, b1 RT_VIEW has been, b2 RT_PART too (for the next RT_DRAW), b3 the spheres' scene is in card memory
static uint8_t rt_inks[3][16] = { { 0, 1, 4, 7, 8, 17, 3, 6, 16, 13, 26, 9, 18, 10, 20, 11 }, { 0, 7, 6, 26 }, { 0, 26 } };
#define rt_ink_rgb ((float (*)[3])(void *)((uint8_t *)zc_buf + 1792))
static int rt_nink, rt_cmode, rt_cw;             // the canvas: inks, mode, dots across (0: none)
#define rt_rowrgb ((uint8_t *)zc_buf)               // (both: the V9990 row's colours, for the canvas: the Z cache's SRAM, idle in the job)
static uint32_t rt_band_cdots;
static void rt_canvas_setup(int mode) {
    rt_cmode = mode; rt_nink = mode == 0 ? 16 : mode == 1 ? 4 : 2; rt_cw = 160 << mode;
    for (int i = 0; i < rt_nink; i++) {
        const int n = rt_inks[mode][i] % 27;     // n = 9 G + 3 R + B, each 0, half, full
        rt_ink_rgb[i][0] = ((n / 3) % 3) * 0.5f; rt_ink_rgb[i][1] = (n / 9) * 0.5f; rt_ink_rgb[i][2] = (n % 3) * 0.5f;
    }
}
// the canvas ink for a colour at dot x, y: the colour moved by the dither's threshold, then the
// nearest of the inks
static uint8_t rt_pen(float r, float g, float b, int x, int y) {
    const float t = (rt_bayer[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f - 0.5f, k = rt_nink >= 16 ? 0.35f : 0.6f;
    r += t * k; g += t * k; b += t * k;
    int best = 0; float bd = 1e9f;
    for (int i = 0; i < rt_nink; i++) {
        const float dr = r - rt_ink_rgb[i][0], dg = g - rt_ink_rgb[i][1], db = b - rt_ink_rgb[i][2];
        const float d = dr * dr * 0.30f + dg * dg * 0.59f + db * db * 0.11f;
        if (d < bd) { bd = d; best = i; }
    }
    return (uint8_t)best;
}

static void rt_default(void) {
    rt_things_t *const k = (rt_things_t *)(void *)mem_ptr_nz(RT_MEM);
    memset(k, 0, sizeof *k); rs_on |= 8;
    static const float sp[4][5] = { { 5, 15, 8, 5, 0 }, { -6, 12, 4, 3, 0 }, { 1, 10, 2, 2, 1 }, { 0, 9, 5, 1, 2 } };
    for (int i = 0; i < 4; i++) { rt_sph_t *const s = &k->sph[i]; s->x = sp[i][0]; s->y = sp[i][1]; s->z = sp[i][2]; s->r = sp[i][3]; s->m = (uint8_t)sp[i][4]; }
    static const float mt[3][4] = { { 0.8f, 0.8f, 0.8f, 0.5f }, { 0.0f, 1.0f, 0.0f, 0.2f }, { 0.0f, 0.8f, 0.8f, 0.3f } };
    for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) k->mat[i][j] = mt[i][j];
    rt_cam[0] = 0; rt_cam[1] = 0; rt_cam[2] = 5;
    rt_tgt[0] = 1; rt_tgt[1] = 8; rt_tgt[2] = 4;
    rt_fov = 0.45f;
    rt_lt[0] = 9; rt_lt[1] = 6; rt_lt[2] = 16;
    rt_soft = 0.125f; rt_amb = 0.05f;
}
static rt_things_t *rt_kept(void) { if (!(rs_on & 8)) rt_default(); return (rt_things_t *)(void *)mem_ptr_nz(RT_MEM); }
static void rt_reset(void) { rs_on = 0; rt_y = -1; rt_us = 0; rt_rows_done = 0; rt_target = 0; }

static uint8_t UB_HOT(rt_rnd)(void) {
    ++rngX;
    rngA = (uint8_t)(rngA ^ rngC ^ rngX);
    rngB = (uint8_t)(rngB + rngA);
    rngC = (uint8_t)((rngC + (rngB >> 1)) ^ rngA);
    return rngC;
}
static inline float rt_rf(void) { return (float)(int8_t)rt_rnd() / 256.0f; }   // about -0.5..0.5

static inline float rtv_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline void rtv_norm(float *a) { const float l = 1.0f / sqrtf(rtv_dot(a, a)); a[0] *= l; a[1] *= l; a[2] *= l; }
static inline void rtv_cross(float *o, const float *a, const float *b) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }

#define RT_SKY 255
#define RT_FLOOR 254
// the ray o + t d (d of length 1): the nearest of the floor (z = 0, going down) and the spheres
static int UB_3D(rt_trace)(const float *o, const float *d, float *dist, float *n) {
    int hit = RT_SKY;
    float t = -o[2] / d[2];
    if (t > 0.01f) { hit = RT_FLOOR; *dist = t; n[0] = 0; n[1] = 0; n[2] = 1; }
    for (int i = 0; i < RT_SPH; i++) {
        const rt_sph_t *s = &rt_sph[i];
        if (s->r <= 0) continue;
        rt_band_tests++;
        const float oc[3] = { o[0] - s->x, o[1] - s->y, o[2] - s->z };
        const float b = rtv_dot(d, oc), c = rtv_dot(oc, oc) - s->r * s->r;
        float q = b * b - c;
        if (q > 0) {
            q = -b - sqrtf(q);
            if (q > 0.01f && (hit == RT_SKY || q < *dist)) {
                *dist = q;
                n[0] = oc[0] + d[0] * q; n[1] = oc[1] + d[1] * q; n[2] = oc[2] + d[2] * q;
                rtv_norm(n);
                hit = s->m;
            }
        }
    }
    return hit;
}
static inline float rt_raise(float p, int k) { while (k--) p = p * p; return p; }
// one bounce: the colour seen along o, d (o, d moved on for the next bounce) -> its reflectivity
static float UB_3D(rt_sample)(float *o, float *d, float *col) {
    float t, n[3];
    const int hit = rt_trace(o, d, &t, n);
    if (hit == RT_SKY) {
        const float k = rt_raise(1.0f - d[2], 2);
        col[0] = 0.1f + 0.7f * k; col[1] = 0.0f + 0.2f * k; col[2] = 0.3f + 0.5f * k;
        return 0;
    }
    o[0] += d[0] * t; o[1] += d[1] * t; o[2] += d[2] * t;
    const float dn = rtv_dot(n, d);
    float half[3] = { d[0] - n[0] * dn * 2, d[1] - n[1] * dn * 2, d[2] - n[2] * dn * 2 };
    rtv_norm(half);
    float l[3] = { rt_lt[0] + rt_rf() * rt_soft - o[0], rt_lt[1] + rt_rf() * rt_soft - o[1], rt_lt[2] - o[2] };
    rtv_norm(l);
    float lam = rtv_dot(l, n);
    float t2, n2[3];
    if (lam < 0 || rt_trace(o, l, &t2, n2) != RT_SKY) lam = 0;
    if (hit == RT_FLOOR) {
        const float dd = lam * 0.2f + 0.1f, tt = dd * 3.0f;
        col[0] = col[1] = col[2] = tt;
        const bool dark = ((int)(ceilf(o[0] * 0.2f) + ceilf(o[1] * 0.2f))) & 1;
        if (dark) { col[1] = col[2] = dd; }
        return 0;
    }
    const float *m = rt_mat[hit < RT_MAT ? hit : 0];
    float spec = lam > 0 ? rt_raise(rtv_dot(l, half), 5) : 0;
    const float k = lam * lam + rt_amb;
    col[0] = m[0] * k + spec; col[1] = m[1] * k + spec; col[2] = m[2] * k + spec;
    d[0] = half[0]; d[1] = half[1]; d[2] = half[2];
    return m[3];
}

#include "copro_scene.inc"

static unsigned rt_dither(float r, float g, float b, int x, int y) {
    const float th = (rt_bayer[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f;
    int R = (int)(r * 7.0f + th), G = (int)(g * 7.0f + th), B = (int)(b * 3.0f + th);
    R = R < 0 ? 0 : R > 7 ? 7 : R; G = G < 0 ? 0 : G > 7 ? 7 : G; B = B < 0 ? 0 : B > 3 ? 3 : B;
    return (unsigned)(G << 5 | R << 2 | B);
}
// BD16 (|GFX,16): G5 R5 B5, dithered a little (a 32nd's steps)
static unsigned rt_dither16(float r, float g, float b, int x, int y) {
    const float th = (rt_bayer[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f;
    int R = (int)(r * 31.0f + th), G = (int)(g * 31.0f + th), B = (int)(b * 31.0f + th);
    R = R < 0 ? 0 : R > 31 ? 31 : R; G = G < 0 ? 0 : G > 31 ? 31 : G; B = B < 0 ? 0 : B > 31 ? 31 : B;
    return (unsigned)(G << 10 | R << 5 | B);
}
static void rt_start(int x, int y, int w, int h, int rays, int step) {
    { const rt_things_t *const k = rt_kept(); if (!(rs_on & 1)) memcpy(rt_run, k, sizeof *k); }
    rt_cw = 0; rt_xs = 1.0f;
    if (rt_target >= 1 && rt_target <= 3) {     // the canvas alone: its own dots (wide or narrow)
        rt_canvas_setup(rt_target - 1);
        x = 0; y = 0; w = rt_cw; h = 200;
        rt_xs = (float)(1.0 / target_aspect(rt_target));
    } else {
        if (rt_target >= 4 && rt_target <= 6) { rt_canvas_setup(rt_target - 4); x = 0; y = 0; mandel_size(0, &w, &h); }   // (both: all of the V9990's picture)
        if (w <= 0 || h <= 0) { x = vpx0; y = vpy0; w = vpw; h = vph; }
        if (w > (rs_on & 1 ? 512 : 256)) w = rs_on & 1 ? 512 : 256;
    }
    if ((rs_on & 2) && !(rt_target >= 1 && rt_target <= 3)) rt_xs = 1.0f / RS->aspect;
    rt_x0 = x; rt_y0 = y; rt_w = w; rt_h = h; rt_end = h;
    rt_rays = rays < 1 ? 1 : rays > 64 ? 64 : rays;
    rt_step = step < 1 ? 1 : step > 8 ? 8 : step;
    float fw[3] = { rt_tgt[0] - rt_cam[0], rt_tgt[1] - rt_cam[1], rt_tgt[2] - rt_cam[2] };
    rtv_norm(fw);
    const float zup[3] = { 0, 0, 1 };
    rtv_cross(rt_right, fw, zup); rtv_norm(rt_right);
    rtv_cross(rt_up, rt_right, fw); rtv_norm(rt_up);
    for (int i = 0; i < 3; i++) rt_fwd[i] = fw[i];
    rt_pix = rt_fov / (h / 2.0f);
    rngA = rngB = rngC = rngX = 0;
    rt_tests = 0; rt_rows_done = 0;
    rt_t0 = (uint64_t)hal_now_cycles() / 4u;
    rt_us = 0;
    rt_y = 0;
    if (rs_on & 1) rs_begin(w, h, !rt_cw || (rt_target >= 1 && rt_target <= 3));
    if (rs_on & 4) { rngA = (uint8_t)RS->part[2]; rngX = (uint8_t)(RS->part[3] * 7); rs_on &= (uint8_t)~4; }
}
// one band of rows (rt_step tall): traced, dithered, written (both pages when double buffered)
static void rt_band(void) {
    place_3d();
    rt_band_tests = 0;
    const int y = rt_y, dw2 = rt_w / 2, dh2 = rt_h / 2;
    uint8_t *const run = span_run;
    for (int x = 0; x < rt_w; x += rt_step) {
        float acc[3] = { 0, 0, 0 };
        if (rs_on & 1) rs_dot((float)(x - dw2), (float)(dh2 - y), rt_rays, acc);
        else for (int p = 0; p < rt_rays; p++) {
            float xp = (float)(x - dw2) * rt_xs, yp = (float)(dh2 - y);
            if (rt_rays > 1) { xp += rt_rf(); yp += rt_rf(); }
            float o[3] = { rt_cam[0], rt_cam[1], rt_cam[2] }, d[3], col[3];
            for (int i = 0; i < 3; i++) d[i] = rt_fwd[i] + (rt_right[i] * xp + rt_up[i] * yp) * rt_pix;
            rtv_norm(d);
            const float r1 = rt_sample(o, d, col);
            acc[0] += col[0]; acc[1] += col[1]; acc[2] += col[2];
            if (r1 > 0) {
                const float r2 = rt_sample(o, d, col);
                acc[0] += col[0] * r1; acc[1] += col[1] * r1; acc[2] += col[2] * r1;
                if (r2 > 0) {
                    rt_sample(o, d, col);
                    acc[0] += col[0] * r1 * r2; acc[1] += col[1] * r1 * r2; acc[2] += col[2] * r1 * r2;
                }
            }
        }
        const float k = 1.0f / rt_rays;
        const float cr = acc[0] * k, cg = acc[1] * k, cb = acc[2] * k;
        if (rt_target >= 1 && rt_target <= 3) { // the canvas alone: its dots (a block of step x step)
            for (int j = 0; j < rt_step && y + j < rt_h; j++)
                for (int i = 0; i < rt_step && x + i < rt_w; i++) { cpc_plot(rt_cmode, x + i, y + j, rt_pen(cr, cg, cb, x + i, y + j)); rt_band_cdots++; }
            continue;
        }
        if (fd_bpp == 16) for (int j = 0; j < rt_step && x + j < rt_w; j++) ((uint16_t *)run)[x + j] = (uint16_t)rt_dither16(cr, cg, cb, rt_x0 + x + j, rt_y0 + y);
        else for (int j = 0; j < rt_step && x + j < rt_w; j++) run[x + j] = (uint8_t)rt_dither(cr, cg, cb, rt_x0 + x + j, rt_y0 + y);
        if (rt_cw) {
            const float c3[3] = { cr, cg, cb };
            for (int j = 0; j < rt_step && x + j < rt_w; j++)
                for (int i = 0; i < 3; i++) { const float v = c3[i] * 255.0f; rt_rowrgb[(x + j) * 3 + i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
        }
    }
    if (rt_target >= 1 && rt_target <= 3) goto rt_done;
    if (rt_cw) {                                // both: the canvas rows that fall on this band
        for (int yc = 0; yc < 200; yc++) {
            const int yv = yc * rt_h / 200;
            if (yv < y || yv >= y + rt_step) continue;
            for (int xc = 0; xc < rt_cw; xc++) {
                const int xv = xc * rt_w / rt_cw;
                const uint8_t *c = &rt_rowrgb[xv * 3];
                cpc_plot(rt_cmode, xc, yc, rt_pen(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, xc, yc));
                rt_band_cdots++;
            }
        }
    }
    for (int j = 0; j < rt_step && y + j < rt_h; j++) {
        const int yy = rt_y0 + y + j;
        if (fd_bpp == 16) {                     // two bytes a dot: one at a time
            const uint16_t *r16 = (const uint16_t *)run;
            for (int x = 0; x < rt_w; x++) { wput_raw(rt_x0 + x, yy, r16[x]); if (pg_double) wput_raw(rt_x0 + x, yy + PAGE_LINES, r16[x]); }
        } else if (fd_vram && fd_bpp == 8) {
            fd_run8(yy, rt_x0, rt_x0 + rt_w - 1, run);
            if (pg_double) fd_run8(yy + PAGE_LINES, rt_x0, rt_x0 + rt_w - 1, run);
        } else for (int x = 0; x < rt_w; x++) { wput_raw(rt_x0 + x, yy, run[x]); if (pg_double) wput_raw(rt_x0 + x, yy + PAGE_LINES, run[x]); }
    }
rt_done:
    rt_tests += rt_band_tests;
    rt_y += rt_step;
    rt_rows_done = rt_y > rt_h ? rt_h : rt_y;
    if (rt_y >= rt_end) { rt_y = -1; rt_us = (uint64_t)hal_now_cycles() / 4u - rt_t0; }
}
static uint32_t rt_elapsed_us(void) { return (uint32_t)(rt_y >= 0 ? (uint64_t)hal_now_cycles() / 4u - rt_t0 : rt_us); }
// the card's time for a band (the timing model): measured on the card (the console's "rt")
#define TM_RT_TEST_US  0.405                    // (the card, 2026-12-07: 0.238 s one ray a dot, 1.815 s eight)
#define TM_RT_DOT_US   0.238
#define TM_RS_TEST_US  0.8                      // (a scene's object looked at, its share of the shading in it: the card's time for a few objects; it is up to twice as fast with many)
#define TM_RT_CDOT_US  0.6                      // (a canvas dot: the nearest ink, cpc_plot; an estimate)
#define TM_SCOPE_US    125.0                    // (a turn of the scope, 8 lines: 3.1-3.8 ms a picture on the card, 2026-12-24)
static double rt_band_us(void) {
    const double v = rt_target >= 1 && rt_target <= 3 ? 0 : TM_RT_DOT_US * (double)rt_w / rt_step;
    const double us = 5.0 + (rs_on & 1 ? TM_RS_TEST_US : TM_RT_TEST_US) * rt_band_tests + v + TM_RT_CDOT_US * rt_band_cdots;
    rt_band_cdots = 0;
    return us;
}

// the console's "rt": the whole default picture traced here, timed -> us; tests -> *tests
uint32_t copro_rt_bench(int rays, int step, uint32_t *tests) {
    place_3d();
    resolve_viewport();
    rs_on &= (uint8_t)~5;
    rt_default();
    rt_start(0, 0, 256, 212, rays, step);
    while (rt_y >= 0) rt_band();
    if (tests) *tests = rt_tests;
    v9990_touch();
    return (uint32_t)rt_us;
}
