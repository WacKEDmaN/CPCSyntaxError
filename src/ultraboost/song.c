// song.c - MOD and VGM files played on the card's OPL4 (song.h)
#include "song.h"
#include <math.h>
#include <string.h>
#include "opl4.h"
#include "opl4io.h"
#include "engine.h"
#if !(defined(UB_DEVICE) && UB_DEVICE)
#define __compiler_memory_barrier() ((void)0)
#endif

static volatile uint8_t kind;                   // 0 nothing plays, 1 MOD, 2 VGM (core 1 plays while it is set)
static volatile bool busy;                      // core 1 is in song_block
static uint8_t loaded;
static char title[33];
static volatile uint32_t played;                // blocks of 8 samples

static void fm(unsigned r, uint8_t v) { opl4_fm_write(r, v); }
static void wv(unsigned r, uint8_t v) { opl4_pcm_write(r, v); }

// ---------------------------------------------------------------- unpacking (RFC 1951, 1952)
typedef struct { const uint8_t *p, *e; uint32_t b, n; bool bad; } bits_t;
typedef struct { uint16_t count[16], sym[288]; } huff_t;
static uint32_t bits(bits_t *s, uint32_t n) {
    while (s->n < n) { if (s->p >= s->e) { s->bad = true; return 0; } s->b |= (uint32_t)*s->p++ << s->n; s->n += 8; }
    const uint32_t v = s->b & ((1u << n) - 1);
    s->b >>= n; s->n -= n;
    return v;
}
static void huff(huff_t *h, const uint8_t *len, int n) {
    uint16_t at[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0; at[1] = 0;
    for (int i = 1; i < 15; i++) at[i + 1] = (uint16_t)(at[i] + h->count[i]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[at[len[i]]++] = (uint16_t)i;
}
static int decode(bits_t *s, const huff_t *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int)bits(s, 1);
        const int c = h->count[l];
        if (code - c < first) return h->sym[index + code - first];
        index += c; first = (first + c) << 1; code <<= 1;
        if (s->bad) break;
    }
    s->bad = true;
    return -1;
}
uint32_t inflate(const uint8_t *src, uint32_t len, uint8_t *dst, uint32_t room) {
    static const uint16_t lb[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const uint8_t le[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const uint16_t db[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static const uint8_t de[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static const uint8_t order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    bits_t s = { src, src + len, 0, 0, false };
    if (len > 18 && src[0] == 0x1F && src[1] == 0x8B) {
        const uint8_t f = src[3];
        s.p += 10;
        if (f & 4) s.p += 2 + (s.p[0] | s.p[1] << 8);
        if (f & 8) while (s.p < s.e && *s.p++) { }
        if (f & 16) while (s.p < s.e && *s.p++) { }
        if (f & 2) s.p += 2;
    }
    uint32_t out = 0;
    // its tables at the end of the room (1.6K: core 0's 4K stack has no space for them)
    typedef struct { huff_t hl, hd; uint8_t l[320]; } work_t;
    if (room < sizeof(work_t) + 4) return 0;
    work_t *const w = (work_t *)(((uintptr_t)dst + room - sizeof(work_t)) & ~(uintptr_t)3);
    room = (uint32_t)((uint8_t *)w - dst);
    uint8_t *const l = w->l;
    for (bool last = false; !last && !s.bad; ) {
        last = bits(&s, 1);
        const uint32_t type = bits(&s, 2);
        if (type == 0) {
            s.b = 0; s.n = 0;
            if (s.p + 4 > s.e) return 0;
            const uint32_t n = s.p[0] | (uint32_t)s.p[1] << 8;
            s.p += 4;
            if (n > (uint32_t)(s.e - s.p) || n > room - out) return 0;
            memcpy(dst + out, s.p, n); s.p += n; out += n;
            continue;
        }
        if (type == 3) return 0;
        int nl = 288, nd = 30;
        if (type == 1) {
            for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            for (int i = 0; i < 30; i++) l[288 + i] = 5;
        } else {
            nl = (int)bits(&s, 5) + 257; nd = (int)bits(&s, 5) + 1;
            const int nc = (int)bits(&s, 4) + 4;
            if (nl > 286 || nd > 30) return 0;
            memset(l, 0, 19);
            for (int i = 0; i < nc; i++) l[order[i]] = (uint8_t)bits(&s, 3);
            huff(&w->hl, l, 19);
            for (int i = 0; i < nl + nd && !s.bad; ) {
                const int y = decode(&s, &w->hl);
                if (y < 0) return 0;
                if (y < 16) { l[i++] = (uint8_t)y; continue; }
                const uint8_t v = y == 16 && i ? l[i - 1] : 0;
                int n = y == 16 ? 3 + (int)bits(&s, 2) : y == 17 ? 3 + (int)bits(&s, 3) : 11 + (int)bits(&s, 7);
                if (i + n > nl + nd) return 0;
                while (n--) l[i++] = v;
            }
        }
        huff(&w->hl, l, nl); huff(&w->hd, l + nl, nd);
        while (!s.bad) {
            const int y = decode(&s, &w->hl);
            if (y < 0) return 0;
            if (y < 256) { if (out >= room) return 0; dst[out++] = (uint8_t)y; continue; }
            if (y == 256) break;
            if (y > 285) return 0;
            uint32_t n = lb[y - 257] + bits(&s, le[y - 257]);
            const int z = decode(&s, &w->hd);
            if (z < 0 || z > 29) return 0;
            const uint32_t d = db[z] + bits(&s, de[z]);
            if (d > out || n > room - out) return 0;
            for (; n; n--, out++) dst[out] = dst[out - d];
        }
    }
    return s.bad ? 0 : out;
}

// ---------------------------------------------------------------- MOD
typedef struct { uint32_t at; uint16_t len, loop, end; int8_t fine; uint8_t vol; bool loops; } inst_t;   // (at: the OPL4's memory)
typedef struct {
    uint8_t inst, vol, fx, par, vib_pos, vib, trem_pos, trem, port, off, loop_row, loop_n, note_delay;
    int8_t vol_add;
    uint16_t cell, period, target;
    uint8_t new_inst;
    bool mute;
} chan_t;
static inst_t *inst;                            // (32 of them, in the OPL4's RAM before the samples)
static chan_t ch[8];
static const uint8_t *m_order, *m_pat;
static uint8_t m_len, m_restart, m_chans, m_npat, m_speed, m_bpm, m_tick, m_row, m_pos, m_delay;
static int16_t m_jump, m_break;
static int32_t m_left;                          // samples x 2 x BPM to the next tick (a tick: 240000)
static float semitone[16], finetune[16];
static const uint8_t sine32[32] = { 0,24,49,74,97,120,141,161,180,197,212,224,235,244,250,253,255,253,250,244,235,224,212,197,180,161,141,120,97,74,49,24 };
static uint8_t tl_of[65];

static void m_pitch(int n, float period) {
    if (period < 1) return;
    float x = 7093789.2f / 2.0f / period / 44100.0f * 2.0f;   // (the OPL4's 1.0 is octave 0: half of 44100)
    int oct = 0;
    while (x >= 2.0f && oct < 7) { x *= 0.5f; oct++; }
    while (x < 1.0f && oct > -7) { x *= 2.0f; oct--; }
    int f = (int)((x - 1.0f) * 1024.0f + 0.5f);
    f = f < 0 ? 0 : f > 1023 ? 1023 : f;
    wv(0x20u + (unsigned)n, (uint8_t)((f & 127) << 1 | 1));
    wv(0x38u + (unsigned)n, (uint8_t)((oct & 15) << 4 | f >> 7));
}
static uint8_t m_pan(int n) { return ch[n].mute ? 8 : (n & 3) == 0 || (n & 3) == 3 ? 14 : 2; }   // (the Amiga's left right right left, 6 dB apart; 8: neither)
static void m_volume(int n, int v) {
    v = v < 0 ? 0 : v > 64 ? 64 : v;
    if (ch[n].mute != !v) { ch[n].mute = !v; wv(0x68u + (unsigned)n, (uint8_t)((opl4_pcm_read(0x68u + (unsigned)n) & 0x80) | m_pan(n))); }   // (the least level is still -48 dB)
    if (v) wv(0x50u + (unsigned)n, (uint8_t)(tl_of[v] << 1 | 1));
}
static float m_fine(const chan_t *c, uint16_t p) { return (float)p * finetune[inst[c->inst].fine & 15]; }
static void m_strike(int n, uint32_t off) {     // the sample from off: a header of this channel's own, and the key
    chan_t *c = &ch[n];
    const inst_t *i = &inst[c->inst];
    wv(0x68u + (unsigned)n, 0);
    if (!i->end) return;
    if (off >= i->end) { if (!i->loops) return; off = i->loop; }
    const uint32_t a = i->at + off, e = i->end - off, lp = i->loop > off ? i->loop - off : i->loops ? 0u : e - 4u;
    const uint32_t loop = i->loops ? lp : e - 4u;
    uint8_t *h = opl4_mem(OPL4_RAM + 12u * (unsigned)n);
    h[0] = (uint8_t)(a >> 16); h[1] = (uint8_t)(a >> 8); h[2] = (uint8_t)a;
    h[3] = (uint8_t)(loop >> 8); h[4] = (uint8_t)loop;
    h[5] = (uint8_t)((0x10000u - e) >> 8); h[6] = (uint8_t)(0x10000u - e);
    h[7] = 0; h[8] = 0xF0; h[9] = 0; h[10] = 0xFF; h[11] = 0;
    wv(0x08u + (unsigned)n, (uint8_t)(0x80 + n));   // (sample 384 + n: the headers at the start of the RAM)
    wv(0x68u + (unsigned)n, (uint8_t)(0x80 | m_pan(n)));
}
static void m_slide(chan_t *c, uint8_t p) { int v = c->vol + (p >> 4 ? p >> 4 : -(p & 15)); c->vol = (uint8_t)(v < 0 ? 0 : v > 64 ? 64 : v); }
static void m_porta(chan_t *c) {
    if (!c->target || !c->period) return;
    if (c->period < c->target) { c->period = (uint16_t)(c->period + c->port); if (c->period > c->target) c->period = c->target; }
    else { c->period = (uint16_t)(c->period > c->port ? c->period - c->port : 1); if (c->period < c->target) c->period = c->target; }
}
static void m_note(int n) {                     // the row's note, struck
    chan_t *c = &ch[n];
    if (c->new_inst) { c->inst = c->new_inst; c->vol = inst[c->inst].vol; }
    if (!c->cell) return;
    if ((c->fx == 3 || c->fx == 5) && c->period) { c->target = c->cell; return; }
    c->period = c->cell; c->vib_pos = c->trem_pos = 0;
    m_pitch(n, m_fine(c, c->period));
    m_volume(n, c->vol);
    m_strike(n, c->fx == 9 ? (uint32_t)c->off << 8 : 0);
}
static void m_rowstart(void) {
    const uint8_t *r = m_pat + (uint32_t)m_order[m_pos] * 64u * 4u * m_chans + (uint32_t)m_row * 4u * m_chans;
    for (int n = 0; n < m_chans; n++, r += 4) {
        chan_t *c = &ch[n];
        c->cell = (uint16_t)((r[0] & 15) << 8 | r[1]);
        c->new_inst = (uint8_t)((r[0] & 0xF0) | r[2] >> 4); if (c->new_inst > 31) c->new_inst = 0;
        c->fx = r[2] & 15; c->par = r[3]; c->vol_add = 0; c->note_delay = 0;
        const uint8_t x = c->par >> 4, y = c->par & 15;
        if (c->fx == 9 && c->par) c->off = c->par;
        if (c->fx == 3 && c->par) c->port = c->par;
        if (c->fx == 4) { if (x) c->vib = (uint8_t)((c->vib & 15) | x << 4); if (y) c->vib = (uint8_t)((c->vib & 0xF0) | y); }
        if (c->fx == 7) { if (x) c->trem = (uint8_t)((c->trem & 15) | x << 4); if (y) c->trem = (uint8_t)((c->trem & 0xF0) | y); }
        if (c->fx == 14 && x == 13 && y) { c->note_delay = y; continue; }
        m_note(n);
        switch (c->fx) {
        case 11: m_jump = c->par; break;
        case 12: c->vol = c->par > 64 ? 64 : c->par; break;
        case 13: m_break = (int16_t)(x * 10 + y); break;
        case 15: if (c->par >= 32) m_bpm = c->par; else if (c->par) m_speed = c->par; break;
        case 14:
            if (x == 1 && c->period > y) c->period = (uint16_t)(c->period - y);
            if (x == 2) c->period = (uint16_t)(c->period + y);
            if (x == 10) m_slide(c, (uint8_t)(y << 4));
            if (x == 11) m_slide(c, y);
            if (x == 14) m_delay = y;
            if (x == 6) { if (!y) c->loop_row = m_row; else { if (!c->loop_n) c->loop_n = y; else c->loop_n--; if (c->loop_n) { m_break = c->loop_row; m_jump = -2; } } }
            break;
        default: break;
        }
        m_pitch(n, m_fine(c, c->period));
        m_volume(n, c->vol);
    }
}
static void m_tickfx(void) {
    for (int n = 0; n < m_chans; n++) {
        chan_t *c = &ch[n];
        const uint8_t x = c->par >> 4, y = c->par & 15;
        float p = 0; int v = c->vol;
        switch (c->fx) {
        case 0: if (c->par) { const int k = m_tick % 3; p = m_fine(c, c->period) * semitone[k == 1 ? x : k == 2 ? y : 0]; } break;
        case 1: c->period = (uint16_t)(c->period > c->par + 113 ? c->period - c->par : c->period ? 113 : 0); break;
        case 2: c->period = (uint16_t)(c->period + c->par > 1712 ? 1712 : c->period ? c->period + c->par : 0); break;
        case 5: m_slide(c, c->par); /* fall through */
        case 3: m_porta(c); break;
        case 6: m_slide(c, c->par); /* fall through */
        case 4: {
            const int d = sine32[c->vib_pos & 31] * (c->vib & 15) >> 7;
            p = m_fine(c, (uint16_t)(c->period + (c->vib_pos & 32 ? -d : d)));
            c->vib_pos = (uint8_t)((c->vib_pos + (c->vib >> 4)) & 63);
            break;
        }
        case 7: { const int d = sine32[c->trem_pos & 31] * (c->trem & 15) >> 6; v += c->trem_pos & 32 ? -d : d; c->trem_pos = (uint8_t)((c->trem_pos + (c->trem >> 4)) & 63); break; }
        case 10: m_slide(c, c->par); break;
        case 14:
            if (x == 9 && y && m_tick % y == 0) m_strike(n, 0);
            if (x == 12 && m_tick == y) c->vol = 0;
            if (x == 13 && m_tick == y) { m_note(n); m_volume(n, c->vol); }
            break;
        default: break;
        }
        if (c->fx != 7) v = c->vol;
        if (c->fx == 14 && x == 13 && m_tick < y) continue;
        if (c->period) m_pitch(n, p > 0 ? p : m_fine(c, c->period));
        m_volume(n, v);
    }
}
static void m_ontick(void) {
    if (m_tick == 0) { m_jump = m_break = -1; m_rowstart(); } else m_tickfx();
    if (++m_tick < m_speed * (1 + m_delay)) return;
    m_tick = 0; m_delay = 0;
    if (m_jump == -2) { m_row = (uint8_t)m_break; return; }   // (a loop in the pattern)
    if (m_jump < 0 && m_break < 0 && ++m_row < 64) return;
    m_row = (uint8_t)(m_break > 0 && m_break < 64 ? m_break : 0);
    m_pos = m_jump >= 0 ? (uint8_t)m_jump : (uint8_t)(m_pos + 1);
    if (m_pos >= m_len) m_pos = m_restart < m_len ? m_restart : 0;
}
static int mod_load(const uint8_t *d, uint32_t len) {
    if (len < 1084 + 1024) return SONG_UNKNOWN;
    const uint8_t *t = d + 1080;
    int chans = 0;
    if (!memcmp(t, "M.K.", 4) || !memcmp(t, "M!K!", 4) || !memcmp(t, "FLT4", 4) || !memcmp(t, "4CHN", 4)) chans = 4;
    else if (!memcmp(t + 1, "CHN", 3) && t[0] >= '1' && t[0] <= '8') chans = t[0] - '0';
    if (!chans) return SONG_UNKNOWN;
    m_chans = (uint8_t)chans; m_len = d[950]; m_restart = d[951]; m_order = d + 952; m_pat = d + 1084;
    if (!m_len || m_len > 128) return SONG_BAD;
    int most = 0;
    for (int i = 0; i < 128; i++) if (d[952 + i] > most) most = d[952 + i];
    m_npat = (uint8_t)(most + 1);
    uint32_t at = 1084u + (uint32_t)m_npat * 256u * (uint32_t)chans, to = OPL4_RAM + 0x400u;
    if (at > len) return SONG_BAD;
    inst = (inst_t *)(void *)opl4_mem(OPL4_RAM + 0x100u);
    memset(inst, 0, 32 * sizeof *inst);
    for (int i = 1; i < 32; i++) {              // each sample into the OPL4's memory, 8 silent bytes after it
        const uint8_t *h = d + 20 + 30 * (i - 1);
        inst_t *n = &inst[i];
        uint32_t l = (uint32_t)(h[22] << 8 | h[23]) * 2u, lp = (uint32_t)(h[26] << 8 | h[27]) * 2u, ll = (uint32_t)(h[28] << 8 | h[29]) * 2u;
        if (at + l > len) l = len > at ? len - at : 0;
        n->fine = (int8_t)(h[24] & 15); n->vol = h[25] > 64 ? 64 : h[25];
        n->loops = ll > 2 && lp < l;
        const uint32_t keep = l > 65500u ? 65500u : l;
        if (keep > 2) {
            if (to + keep + 8u > OPL4_RAM + OPL4_WAVE_SIZE) return SONG_BIG;
            memcpy(opl4_mem(to), d + at, keep);
            memset(opl4_mem(to + keep), 0, 8);
            n->at = to;
            n->loop = (uint16_t)(n->loops ? (lp < keep ? lp : 0) : keep);
            n->end = (uint16_t)(n->loops ? (lp + ll > keep ? keep : lp + ll) : keep + 6u);
            to += keep + 8u;
        }
        at += l;
    }
    memcpy(title, d, 20); title[20] = 0;
    for (int i = 0; i < 16; i++) { semitone[i] = exp2f(-(float)i / 12.0f); finetune[i] = exp2f(-(float)(i < 8 ? i : i - 16) / 96.0f); }
    for (int v = 1; v < 65; v++) { const int a = (int)(-20.0f * log10f((float)v / 64.0f) / 0.3762f + 0.5f); tl_of[v] = (uint8_t)(a > 127 ? 127 : a); }
    tl_of[0] = 127;
    memset(ch, 0, sizeof ch);
    m_speed = 6; m_bpm = 125; m_tick = m_row = m_pos = m_delay = 0; m_left = 0;
    fm(0x105, 3); wv(0x02, 0x10); wv(0xF8, 0x3F); wv(0xF9, 0x00);
    return SONG_OK;
}

// ---------------------------------------------------------------- VGM
static const uint8_t *v_p, *v_start, *v_end, *v_loop;
static int64_t v_wait;                          // 44100 Hz samples x 48000 still to wait
static bool v_dual;
static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static bool v_step(void) {                      // commands up to the next wait -> false: the end
    while (v_wait <= 0) {
        if (v_p + 4 > v_end) { if (v_p >= v_end || *v_p != 0x66) return false; }
        const uint8_t c = *v_p++;
        switch (c) {
        case 0x5A: case 0x5B: if (v_p[0] >= 0xC0 && v_p[0] < 0xC9 && v_dual) fm(v_p[0], v_p[1] | 0x10); else fm(v_p[0], v_p[1]); v_p += 2; break;
        case 0xAA: case 0xAB: if (v_p[0] >= 0xC0 && v_p[0] < 0xC9) fm(0x100u | v_p[0], v_p[1] | 0x20); else if (v_p[0] != 4 && v_p[0] != 1) fm(0x100u | v_p[0], v_p[1]); v_p += 2; break;
        case 0x5E: fm(v_p[0], v_p[1]); v_p += 2; break;
        case 0x5F: fm(0x100u | v_p[0], v_p[1]); v_p += 2; break;
        case 0xD0: if ((v_p[0] & 0x7F) == 2) wv(v_p[1], v_p[2]); else fm((v_p[0] & 1u) << 8 | v_p[1], v_p[2]); v_p += 3; break;
        case 0x61: v_wait += (int64_t)(v_p[0] | v_p[1] << 8) * 48000; v_p += 2; break;
        case 0x62: v_wait += 735 * 48000; break;
        case 0x63: v_wait += 882 * 48000; break;
        case 0x66: if (!v_loop) return false; v_p = v_loop; v_wait += 48000; break;
        case 0x67: v_p += 6 + (le32(v_p + 2) & 0x7FFFFFFFu); break;   // (v_load has put the samples in)
        case 0x68: v_p += 11; break;
        case 0x90: case 0x91: case 0x95: v_p += 4; break;
        case 0x92: v_p += 5; break;
        case 0x93: v_p += 10; break;
        case 0x94: v_p += 1; break;
        default:
            if (c >= 0x70 && c < 0x80) v_wait += ((c & 15) + 1) * 48000;
            else if (c >= 0x80 && c < 0x90) v_wait += (c & 15) * 48000;
            else if (c == 0x4F || c == 0x50 || (c >= 0x30 && c < 0x40)) v_p += 1;
            else if ((c >= 0x40 && c < 0x60) || (c >= 0xA0 && c < 0xC0)) v_p += 2;
            else if (c >= 0xC0 && c < 0xE0) v_p += 3;
            else if (c >= 0xE0) v_p += 4;
            else return false;
            break;
        }
    }
    return true;
}
static int vgm_load(const uint8_t *d, uint32_t len) {
    if (len < 0x40 || memcmp(d, "Vgm ", 4)) return SONG_UNKNOWN;
    const uint32_t ver = le32(d + 8), at = ver >= 0x150 && le32(d + 0x34) ? 0x34 + le32(d + 0x34) : 0x40, loop = le32(d + 0x1C);
    if (at >= len) return SONG_BAD;
    const uint32_t c2 = ver >= 0x151 && at > 0x50 ? le32(d + 0x50) : 0, c1 = ver >= 0x151 && at > 0x54 ? le32(d + 0x54) : 0;
    const uint32_t c3 = ver >= 0x151 && at > 0x5C ? le32(d + 0x5C) : 0, c4 = ver >= 0x151 && at > 0x60 ? le32(d + 0x60) : 0;
    if (!(c1 | c2 | c3 | c4)) return SONG_UNKNOWN;   // (for no chip there is here)
    v_dual = ((c2 | c1) & 0x40000000u) != 0;
    v_start = d + at; v_end = d + len; v_p = v_start; v_wait = 0;
    v_loop = loop && 0x1C + loop < len ? d + 0x1C + loop : 0;
    for (const uint8_t *p = v_start; p + 7 < v_end && *p == 0x67; ) {   // samples for an OPL4's RAM
        const uint32_t n = le32(p + 3) & 0x7FFFFFFFu;
        if (n > (uint32_t)(v_end - p) - 7u) return SONG_BAD;
        if (p[2] == 0x87 && n > 8) {
            const uint32_t to = OPL4_RAM + le32(p + 11);
            if (to + n - 8 > OPL4_RAM + OPL4_WAVE_SIZE) return SONG_BIG;
            memcpy(opl4_mem(to), p + 15, n - 8);
        }
        p += 7 + n;
    }
    title[0] = 0;
    const uint32_t gd = le32(d + 0x14) ? 0x14 + le32(d + 0x14) : 0;
    if (gd && gd + 14 < len && !memcmp(d + gd, "Gd3 ", 4)) for (int i = 0; i < 32 && gd + 13u + 2u * (uint32_t)i < len; i++) {
        const uint8_t *q = d + gd + 12 + 2 * i;
        title[i] = q[1] ? '?' : (char)(q[0] > 126 ? '?' : q[0]); title[i + 1] = 0;
        if (!title[i]) break;
    }
    if (c3) opl4_fm_rate((float)(c3 & 0x3FFFFFFFu) / 288.0f);
    else if (c1 | c2) opl4_fm_rate((float)((c2 ? c2 : c1) & 0x3FFFFFFFu) / 72.0f);
    else opl4_fm_rate(0);
    if (!c4) { wv(0xF8, 0); wv(0xF9, 0x3F); }
    if (v_dual) fm(0x105, 1);
    return SONG_OK;
}

// ---------------------------------------------------------------- the player
void song_stop_now(void) { if (kind) { kind = 0; loaded = 0; opl4_reset(); opl4_on = false; } }
void song_block(void) {
    const uint8_t k = kind;
    if (!k) return;
    busy = true;
    __compiler_memory_barrier();
    if (kind) {
        played++;
        if (k == 1) { m_left -= 8 * 2 * m_bpm; if (m_left <= 0) { m_left += 240000; m_ontick(); } }
        else {
            v_wait -= 8 * 44100;
            if (v_wait <= 0 && !v_step()) song_stop_now();
        }
    }
    busy = false;
}
void song_stop(void) {
    const bool was = opl4_on;
    kind = 0;
    __compiler_memory_barrier();
    while (busy) { }
    if (was) for (unsigned i = 0; i < 24; i++) wv(0x68 + i, 0x48);   // (damped)
    if (was) for (unsigned b = 0; b < 0x200; b += 0x100) for (unsigned i = 0; i < 9; i++) { fm(b + 0xB0 + i, 0); for (unsigned o = 0; o < 22; o++) fm(b + 0x80 + o, 0xFF); }
    loaded = 0;
}
int song_start(uint8_t *f, uint32_t len, uint8_t *end) {
    place_opl4_back();
    song_stop();
    const bool on = opl4_on;
    opl4_on = false;                            // (core 1 leaves the chip alone while it is set up)
    __compiler_memory_barrier();
#if defined(UB_DEVICE) && UB_DEVICE
    { extern void busy_wait_us_32(uint32_t); busy_wait_us_32(400); }   // (and is out of a block begun)
#endif
    if (len > 18 && f[0] == 0x1F && f[1] == 0x8B) {
        uint8_t *to = f + ((len + 15u) & ~15u);
        len = to < end ? inflate(f, len, to, (uint32_t)(end - to)) : 0;
        if (!len) { opl4_on = on; return SONG_BAD; }
        f = to;
    }
    opl4_reset();
    int r = vgm_load(f, len);
    uint8_t k = 2;
    if (r == SONG_UNKNOWN) { r = mod_load(f, len); k = 1; }
    if (r != SONG_OK) { opl4_reset(); return r; }
    played = 0; loaded = k;
    __compiler_memory_barrier();
    kind = k;
    opl4_on = true;
    return SONG_OK;
}
void song_info(song_info_t *i) {
    memset(i, 0, sizeof *i);
    i->kind = kind; i->state = i->kind ? SONG_PLAYING : SONG_STOPPED;
    if (i->kind == 1) { i->pos = m_pos; i->length = m_len; }
    i->seconds = (uint16_t)(played / 6000u);
    if (loaded) memcpy(i->title, title, sizeof title);
}
