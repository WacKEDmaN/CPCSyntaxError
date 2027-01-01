// copro_scope.inc - the scope (CMD_SCOPE): the sound drawn on the V9990 by the card, by itself, each picture
//
// b0 the wave of each channel that plays, in a grid that follows them; b1 the mix's spectrum; both: the
// spectrum above. The samples come from core 1 (scope.h). A picture is worked out, then written a few lines
// at a time between commands: each line once, whole, so nothing flickers and no second page is needed.
#include "scope.h"
#include "song.h"

#define SC_W 512                                // the widest
#define SC_BARS 64
#define SC_STEP 8                               // lines a turn
typedef struct {
    uint8_t lo[SC_W], hi[SC_W];                 // the grid row's waves: each column's top and bottom dot
    uint8_t age[SCOPE_SRCS];                    // pictures since a channel was last heard; 255: not shown
    uint8_t src[SCOPE_SLOTS];                   // the channels shown, in order
    uint8_t bar[SC_BARS], cap[SC_BARS];         // the bars and their caps, 0-255
    uint8_t hold[SC_BARS];
    int16_t from[SCOPE_SLOTS], mid[SCOPE_SLOTS];   // where in the ring each wave starts, its middle
    float peak[SCOPE_SLOTS];
    char title[40];
} sc_t;
_Static_assert(SCOPE_BYTES + sizeof(sc_t) <= TEXV_MAX, "the scope's memory");
static sc_t *const sc = (sc_t *)(void *)(texv + SCOPE_BYTES);
static volatile uint8_t sc_kind;                // 0: off
static int16_t sc_ax, sc_ay, sc_aw, sc_ah;      // the area asked for (w 0: the viewport)
static int sc_x, sc_y, sc_w, sc_h;              // this picture's
static uint8_t sc_sf;                           // the SURFACE it was turned on in (0: the V9990's picture), and
static uint32_t sc_sf_at;                       // where: it stays there, whatever is drawn elsewhere meanwhile
static int sc_row = -1;                         // the next line; -1: a picture done
static int sc_n, sc_cols, sc_rows, sc_head, sc_spec, sc_nb;
static uint32_t sc_field;
static uint32_t sc_us;                          // (the console's "scope": the last picture's time)

static void scope_off(void) { if (sc_kind) { sc_kind = 0; sc_row = -1; scope_stop(); } }
static void scope_leave(uint32_t col) { if (sc_sf && ((sc_sf_at >> 16) & ~1u) == col) scope_off(); }   // (its memory is given back)
static void scope_on(int kind) {
    if (!sc_kind) {
        (void)copro_scratch();                  // (the texture copy forgotten: its memory is the scope's now)
        memset(sc, 0, sizeof *sc);
        memset(sc->age, 255, sizeof sc->age);
        scope_start((int16_t *)(void *)texv);
        sc_n = 0;
    }
    sc_kind = (uint8_t)kind; sc_row = -1;
}
// CMD_SCOPE. The same again changes nothing: a program may send it as often as it likes, to be sure it is still on
static bool scope_set(int kind, int x, int y, int w, int h) {
    if (!kind) { scope_off(); return true; }
    if (kind > 3 || !fd_vram || fd_bpp < 8) return false;
    if (sf_mode && w <= 0) { x = vpx0; y = vpy0; w = vpw; h = vph; }    // (the viewport is the next program's, later)
    if (sc_kind == kind && sc_sf == sf_mode && (!sf_mode || sc_sf_at == sf_at) && sc_ax == x && sc_ay == y && sc_aw == w && sc_ah == h) return true;
    sc_ax = (int16_t)x; sc_ay = (int16_t)y; sc_aw = (int16_t)w; sc_ah = (int16_t)h;
    sc_sf = sf_mode; sc_sf_at = sf_at;
    scope_on(kind);
    return true;
}

// ---------------------------------------------------------------- the spectrum
// 1024 samples at 24 kHz (Hann), as 512 complex ones; bars from 40 Hz to 11 kHz, the same step in pitch each
static void sc_fft(float *re, float *im) {      // 512 points in place
    for (unsigned i = 1, j = 0; i < 512; i++) {
        unsigned b = 256;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (unsigned len = 2; len <= 512; len <<= 1) {
        const float a = -6.2831853f / (float)len, wr = cosf(a), wi = sinf(a);
        float cr = 1, ci = 0;
        for (unsigned k = 0; k < len / 2; k++) {
            for (unsigned i = k; i < 512; i += len) {
                const unsigned j = i + len / 2;
                const float xr = re[j] * cr - im[j] * ci, xi = re[j] * ci + im[j] * cr;
                re[j] = re[i] - xr; im[j] = im[i] - xi; re[i] += xr; im[i] += xi;
            }
            const float t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
        }
    }
}
static void sc_spectrum(void) {
    float *const re = (float *)copro_small_scratch(), *const im = re + 512;
    _Static_assert(sizeof w_work >= 4096, "the FFT's memory");
    const int16_t *const m = (const int16_t *)(const void *)texv + SCOPE_SLOTS * SCOPE_LEN;
    const uint32_t p = scope_pos * 4u;
    const float wr = cosf(6.2831853f / 1024.0f), wi = sinf(6.2831853f / 1024.0f);
    float cr = 1, ci = 0;
    for (unsigned i = 0; i < 1024; i++) {
        const float v = (float)m[(p + i) % SCOPE_MIX] * (0.5f - 0.5f * cr);
        if (i & 1) im[i >> 1] = v; else re[i >> 1] = v;
        const float t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
    }
    sc_fft(re, im);
    // the real signal's spectrum out of the two halves: power in re[0..255] (bins 0-255) and im[0..255] (256-511)
    static const float top = 8.1f;              // octaves above 40 Hz
    const float octs = top / (float)sc_nb;
    float f0 = 40.0f * 1024.0f / 24000.0f;
    const float up = exp2f(octs);
    for (int b = 0; b < sc_nb; b++) {
        const float f1 = f0 * up;
        int k0 = (int)(f0 + 0.5f), k1 = (int)(f1 + 0.5f);
        if (k1 <= k0) k1 = k0 + 1;
        float most = 0;
        for (int k = k0; k < k1 && k < 512; k++) {
            const unsigned q = (512u - (unsigned)k) & 511u;
            const float er = 0.5f * (re[k] + re[q]), ei = 0.5f * (im[k] - im[q]);
            const float orr = 0.5f * (im[k] + im[q]), oi = 0.5f * (re[q] - re[k]);
            const float a = -6.2831853f * (float)k / 1024.0f, c = cosf(a), s = sinf(a);
            const float xr = er + orr * c - oi * s, xi = ei + orr * s + oi * c;
            const float pw = xr * xr + xi * xi;
            if (pw > most) most = pw;
        }
        // 48 dB of height; 3 dB an octave up, as music falls off
        const float full = 32768.0f * 256.0f;
        float h = 0;
        if (most > 1.0f) h = (3.0103f * log2f(most / (full * full)) + 6.0f + 3.0f * octs * (float)b + 48.0f) * (255.0f / 48.0f);
        const int v = h < 0 ? 0 : h > 255 ? 255 : (int)h, was = sc->bar[b];
        sc->bar[b] = (uint8_t)(v >= was ? v : was - v > 10 ? was - 10 : v);
        if (sc->bar[b] >= sc->cap[b]) { sc->cap[b] = sc->bar[b]; sc->hold[b] = 25; }
        else if (sc->hold[b]) sc->hold[b]--;
        else sc->cap[b] = (uint8_t)(sc->cap[b] > 3 ? sc->cap[b] - 3 : 0);
        f0 = f1;
    }
}

// ---------------------------------------------------------------- the waves
static void sc_channels(void) {                 // which channels are shown: those heard in the last 3 seconds
    bool changed = false;
    for (int i = 0; i < SCOPE_SRCS; i++) {
        if (scope_heard[i]) { scope_heard[i] = 0; if (sc->age[i] == 255) changed = true; sc->age[i] = 0; }
        else if (sc->age[i] != 255 && ++sc->age[i] > 180) { sc->age[i] = 255; changed = true; }
    }
    if (!changed) return;
    sc_n = 0;
    for (int i = 0; i < SCOPE_SRCS; i++) {
        const bool on = sc->age[i] != 255 && sc_n < SCOPE_SLOTS;
        const int s = on ? sc_n++ : 255;
        if (on && scope_slot[i] != s) {         // (a new place: from silence)
            memset((int16_t *)(void *)texv + s * SCOPE_LEN, 0, SCOPE_LEN * 2);
            sc->src[s] = (uint8_t)i; sc->peak[s] = 0;
        }
        scope_slot[i] = (uint8_t)s;
    }
}
#define SC_SHOWN 120                            // samples across a wave: 10 ms
static void sc_find(int s) {                    // where wave s starts: the first rise after its lowest point, so it stands still
    const int16_t *const r = (const int16_t *)(const void *)texv + s * SCOPE_LEN;
    const uint32_t p = scope_pos * 2u + 8u;     // (the oldest, and a little on: core 1 goes on writing)
    int32_t lo = 32767, hi = -32768;
    int at = 0;
    for (int i = 0; i < SCOPE_LEN - 8; i++) {
        const int v = r[(p + (uint32_t)i) % SCOPE_LEN];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    const int mid = (lo + hi) / 2;
    int low = 32767;
    const int room = SCOPE_LEN - 8 - SC_SHOWN;
    for (int i = 0; i < room; i++) { const int v = r[(p + (uint32_t)i) % SCOPE_LEN]; if (v < low) { low = v; at = i; } }
    while (at < room && r[(p + (uint32_t)at) % SCOPE_LEN] < mid) at++;
    sc->from[s] = (int16_t)((p + (uint32_t)at) % SCOPE_LEN);
    sc->mid[s] = (int16_t)mid;
    const float a = (float)(hi - lo) * 0.5f;    // its height follows the loudest of the last second or so
    sc->peak[s] = a > sc->peak[s] ? a : sc->peak[s] * 0.985f;
}
static int sc_cells(int row) { return row < sc_rows - 1 ? sc_cols : sc_n - sc_cols * (sc_rows - 1); }   // (the last row's share the width)
static void sc_columns(int row, int ch) {       // the row's waves -> lo, hi; ch: a cell's height
    const int n = sc_cells(row), half = (ch - 3) / 2;
    for (int c = 0; c < n; c++) {
        const int s = row * sc_cols + c, x0 = c * sc_w / n, x1 = (c + 1) * sc_w / n - 1, w = x1 - x0;
        const int16_t *const r = (const int16_t *)(const void *)texv + s * SCOPE_LEN;
        const float k = (float)half / (sc->peak[s] > 100.0f ? sc->peak[s] : 100.0f);
        int was = -1;
        for (int x = 0; x < w; x++) {
            const uint32_t q = (uint32_t)(x * SC_SHOWN * 256 / w), i = q >> 8;
            const int f = (int)(q & 255), a = r[((uint32_t)sc->from[s] + i) % SCOPE_LEN], b = r[((uint32_t)sc->from[s] + i + 1) % SCOPE_LEN];
            int v = 1 + half - (int)((float)(a + ((b - a) * f >> 8) - sc->mid[s]) * k);
            v = v < 1 ? 1 : v > ch - 2 ? ch - 2 : v;
            const int o = was < 0 ? v : was;
            sc->lo[x0 + x] = (uint8_t)(v < o ? v : o); sc->hi[x0 + x] = (uint8_t)(v > o ? v : o);
            was = v;
        }
        sc->lo[x1] = 255; sc->hi[x1] = 0;       // (the line between two cells)
    }
}
static uint8_t sc_colour(int src) { return src < SCOPE_PCM ? 0xE3 : src < SCOPE_PSG ? 0x9C : src < SCOPE_PC_R ? 0xFC : 0x7F; }
static void sc_text(uint8_t *run, int x, int y, const char *t, uint8_t c) {   // line y (0-7) of a text
    for (; *t && x + 8 <= sc_w; t++, x += 8) {
        const uint8_t g = font_ub8[(uint8_t)*t * 8 + y];
        for (int i = 0; i < 8; i++) if (g & 0x80 >> i) run[x + i] = c;
    }
}
static void sc_label(char *t, int src) {
    const char *k = src < SCOPE_PCM ? "FM" : src < SCOPE_PSG ? "CH" : src < SCOPE_PC_R ? "PSG " : src < SCOPE_PC_L ? "R " : "L ";
    while (*k) *t++ = *k++;
    if (src >= SCOPE_PSG) { *t++ = (char)('A' + (src - SCOPE_PSG) % 3); *t = 0; return; }
    const int n = (src < SCOPE_PCM ? src : src - SCOPE_PCM) + 1;
    if (n > 9) *t++ = (char)('0' + n / 10);
    *t++ = (char)('0' + n % 10); *t = 0;
}

// ---------------------------------------------------------------- a picture
static bool sc_begin(void) {
    sc_x = sc_aw > 0 ? sc_ax : vpx0; sc_y = sc_aw > 0 ? sc_ay : vpy0;
    sc_w = sc_aw > 0 ? sc_aw : vpw; sc_h = sc_aw > 0 ? sc_ah : vph;
    if (sc_x < 0 || sc_y < 0) return false;
    if (sc_w > imgw - sc_x) sc_w = imgw - sc_x;
    if (sc_h > imgh - sc_y) sc_h = imgh - sc_y;
    if (sc_h > 480) sc_h = 480;                 // (no viewport: the image is taller than any screen)
    if (sc_w > SC_W) sc_w = SC_W;
    if (sc_w < 64 || sc_h < 24 || !fd_vram || fd_bpp < 8) return false;
    sc_channels();
    song_info_t si;
    song_info(&si);
    sc_head = si.state && sc_h >= 96 ? 12 : 0;  // the song's name and time on top
    if (sc_head) {
        const int fit = sc_w / 8 - 7;
        char *t = sc->title;
        int n = 0;
        for (; n < fit && n < 32 && si.title[n]; n++) t[n] = si.title[n];
        for (; n < fit && n < 32; n++) t[n] = ' ';
        const unsigned m = si.seconds / 60u % 100u, s = si.seconds % 60u;
        t[n++] = ' '; t[n++] = m > 9 ? (char)('0' + m / 10) : ' '; t[n++] = (char)('0' + m % 10); t[n++] = ':';
        t[n++] = (char)('0' + s / 10); t[n++] = (char)('0' + s % 10); t[n] = 0;
    }
    const int left = sc_h - sc_head;
    sc_spec = sc_kind == 2 ? left : sc_kind == 3 ? left * 2 / 5 : 0;
    sc_nb = sc_w / 8 > SC_BARS ? SC_BARS : sc_w / 8;
    if (sc_kind & 2) sc_spectrum();
    if (sc_kind & 1) {
        for (int s = 0; s < sc_n; s++) sc_find(s);
        sc_cols = sc_n <= 3 ? 1 : sc_n <= 8 ? 2 : sc_n <= 15 ? 3 : 4;
        sc_rows = (sc_n + sc_cols - 1) / sc_cols;
    }
    return true;
}
static void sc_line(int y, uint8_t *run) {      // line y of the area
    memset(run, 0, (size_t)sc_w);
    if (y < sc_head) { if (y >= 1 && y < 9) sc_text(run, 0, y - 1, sc->title, 0xFF); return; }
    y -= sc_head;
    if (y < sc_spec) {                          // the bars, from the bottom up
        const int h = sc_spec - 2, up = h - y;  // (up 1: the lowest line)
        if (up < 1) return;
        static const uint8_t ramp[8] = { 0xC0, 0xE0, 0xE8, 0xF0, 0xFC, 0xBC, 0x7C, 0x1C };
        const uint8_t c = ramp[(up - 1) * 8 / h];
        for (int b = 0; b < sc_nb; b++) {
            const int x0 = b * sc_w / sc_nb, x1 = (b + 1) * sc_w / sc_nb - 1;
            const int top = sc->bar[b] * h / 255, cap = sc->cap[b] * h / 255;
            const uint8_t v = up <= top || up == 1 ? c : up == cap ? 0xFF : 0;
            if (v) memset(run + x0, v, (size_t)(x1 - x0));
        }
        return;
    }
    y -= sc_spec;
    const int gh = sc_h - sc_head - sc_spec;
    if (gh <= 0 || !sc_n) return;
    int ch = gh / sc_rows;
    if (ch > 254) ch = 254;
    const int row = y / ch, in = y % ch;
    if (row >= sc_rows || ch < 6) return;
    if (in == 0) sc_columns(row, ch);
    const int n = sc_cells(row);
    if (in == ch - 1) { memset(run, 0x25, (size_t)sc_w); return; }
    for (int c = 0; c < n; c++) {
        const int s = row * sc_cols + c, x0 = c * sc_w / n, x1 = (c + 1) * sc_w / n - 1;
        const uint8_t col = sc_colour(sc->src[s]);
        if (in >= 1 && in < 9 && ch >= 20) { char t[8]; sc_label(t, sc->src[s]); sc_text(run, x0 + 2, in - 1, t, 0x6D); }
        for (int x = x0; x < x1; x++) if (in >= sc->lo[x] && in <= sc->hi[x]) run[x] = col;
        if (c < n - 1) run[x1] = 0x25;
    }
}
// a turn: true, lines were written (or a picture worked out)
static bool scope_lines(void) {   // (in flash: inlined, 5K of it went into SRAM with copro_task)
    place_3d();
    if (sc_row < 0) {
        const uint32_t f = v9990_field();
        if (f == sc_field) return false;
        sc_field = f;
    }
    const uint32_t t0 = (uint32_t)(hal_now_cycles() / 4);
    static uint32_t us;
    resolve_viewport();
    if (sc_row < 0) {
        if (!sc_begin()) return false;
        sc_row = 0; us = 0;
    } else if (!fd_vram || fd_bpp < 8 || sc_x + sc_w > imgw) { sc_row = -1; return false; }   // (the mode changed)
    else for (int k = 0; k < SC_STEP && sc_row < sc_h; k++, sc_row++) {
        uint8_t *const run = span_run;
        sc_line(sc_row, run);
        for (int p = 0; p < (pg_double && sc_sf == sf_mode ? 2 : 1); p++) {
            const int yy = sc_y + sc_row + p * PAGE_LINES;
            if (fd_bpp == 8) fd_run8(yy, sc_x, sc_x + sc_w - 1, run);
            else for (int x = 0; x < sc_w; x++) {   // G3 R3 B2 -> G5 R5 B5
                const unsigned v = run[x], g = v >> 5, r = v >> 2 & 7, b = v & 3;
                wput_raw(sc_x + x, yy, (g << 2 | g >> 1) << 10 | (r << 2 | r >> 1) << 5 | (b << 3 | b << 1 | b >> 1));
            }
        }
    }
    us += (uint32_t)(hal_now_cycles() / 4) - t0;
    if (sc_row >= sc_h) { sc_row = -1; sc_us = us; }
    return true;
}
static __attribute__((noinline)) bool scope_turn(void) {
    if (sc_sf == sf_mode && (!sf_mode || sc_sf_at == sf_at)) return scope_lines();
    const uint8_t m = sf_mode; const uint32_t at = sf_at;   // another picture is drawn in now: back to the scope's for this turn
    const bool two = pg_double;
    sf_mode = sc_sf; sf_at = sc_sf_at; pg_double = false;
    const bool did = scope_lines();
    sf_mode = m; sf_at = at; pg_double = two;
    resolve_viewport();
    return did;
}
uint32_t copro_scope_us(void) { return sc_us; }
void copro_scope(int kind) { sc_ax = sc_ay = 0; sc_aw = 256; sc_ah = 212; sc_sf = sf_mode; sc_sf_at = sf_at; if (kind > 0 && kind < 4) scope_on(kind); else scope_off(); }
