// copro_scene.inc - scenes written as text, in the way of POV-Ray's language, for the raytracer (included by copro_rt.inc).
// RT_SCENE reads a text in card memory into objects, materials, lights and a camera; RT_DRAW then draws that scene
// (until RT_DEFAULT, or one of the commands of the spheres' scene). Written for this card: a part of the language, with
// its meanings (y up, z away from the eye, the left-handed turns), and nothing of POV-Ray's own program.
//
//   camera { location <x,y,z> look_at <x,y,z> angle degrees }      light_source { <x,y,z> colour [area_light ..] [shadowless] }
//   background { colour }   sky_sphere { pigment { gradient y color_map { [0 colour] [1 colour] } } }   fog { distance d colour }
//   sphere { c, r }  box { a, b }  plane { n, d }  cylinder { a, b, r }  cone { a, r, b, r }  torus { R, r }  disc { c, n, r }
//   triangle { a, b, c }  union { objects }  object { Name }
//     each with: texture { pigment { } finish { } normal { } }  interior { ior n }  translate  rotate  scale
//   pigment: a colour (rgb, rgbt, a name), checker, gradient, marble, wood, bozo (two colours or a color_map), scale, turbulence
//   finish: ambient diffuse phong phong_size specular roughness reflection       normal: bumps, ripples
//   #declare #local #if #else #while #for #end, numbers and vectors with + - * / and functions, clock
//
// All of it is in flash and card memory (SRAM is short); while a picture is traced the objects are in the Z cache's SRAM.
#define RS_MEM 0x650000u                        // card memory: rs_t (64K kept for it)
#define RS_OBJ 32
#define RS_MAT 32
#define RS_LIGHT 4
#define RS_VAR 48
#define RS_LOOP 6
enum { RS_SPHERE = 1, RS_BOX, RS_PLANE, RS_CYL, RS_TORUS, RS_DISC, RS_TRI };
enum { RP_PLAIN, RP_CHECKER, RP_GRADIENT, RP_MARBLE, RP_WOOD, RP_BOZO };
// f: sphere c r; box centre, half sizes, x and y axes, 1 when they are the world's; plane n d; cylinder (and cone) end, axis, length,
// radii; torus c, axis, radii; disc c n r; triangle p, two edges
typedef struct { float f[13]; uint8_t kind, mat, set, pad; } rs_obj_t;
typedef struct {
    float c1[3], c2[3], t1, t2;                 // the pigment: colours, how much of the light behind comes through
    float scale[3], off[3], turb;
    float amb, dif, phong, psize, refl;         // the finish
    float bump, bscale, ior;
    uint8_t pat, axis, ripples, pad;
} rs_mat_t;
typedef struct { float p[3], c[3], soft; uint8_t dark, pad[3]; } rs_light_t;   // (dark: without shadows)
typedef struct { float v[4]; uint8_t n; } rs_val_t;     // n: 1 a number, else a vector (4: with a colour's transmit)
typedef struct { char id[20]; float v[4]; uint32_t at; uint16_t line; uint8_t type, pad; } rs_var_t;   // type 1 number, 3 4 vector, 10 material (at: which), 11 text at at
typedef struct { uint32_t at; float to, step; uint16_t line; uint8_t kind, var; } rs_loop_t;           // kind 0 #if, 1 #while, 2 #for
typedef struct {
    rs_obj_t obj[RS_OBJ];
    rs_mat_t mat[RS_MAT];
    rs_light_t light[RS_LIGHT];
    float loc[3], look[3], tanh;                // (tanh: half the picture's width at 1 from the eye; 0: half its height is 0.5)
    float sky1[3], sky2[3], fogc[3], fog;
    uint8_t nobj, nmat, nlight;
    uint8_t depth;
    // the camera's turn, the picture's dots (RT_VIEW)
    float yaw, pitch, zoom, aspect;
    int part[4];                                // RT_PART: the whole picture's size, where this part of it is
    // this picture's camera
    float eye[3], right[3], up[3], fwd[3], pix, xs, ox, oy;
    // the reader
    const char *text; uint32_t at, end, tok_at; uint16_t line, tok_line;
    char id[20]; float num; uint8_t tok, err; uint32_t err_at; uint16_t err_line; uint8_t deep, nvar, nloop, again;
    uint32_t seed; float clock;
    rs_var_t var[RS_VAR];
    rs_loop_t loop[RS_LOOP];
} rs_t;
_Static_assert(sizeof(rs_t) < 0xF000, "rs_t and RT_MEM");
_Static_assert(sizeof(rs_obj_t) * RS_OBJ <= 1792, "the objects before the inks");
#define RS ((rs_t *)(void *)mem_ptr_nz(RS_MEM))
#define RS_CODE __attribute__((noinline))

// The SDK's own expf, logf, powf, tanf and fmodf come into SRAM with them (1K): these are in flash, right to about 1 in 100000
static RS_CODE float rs_exp(float x) {
    x *= 1.44269504f;                           // 2^x: the whole part is the exponent, the rest a polynomial
    if (x < -120.0f) return 0;
    if (x > 120.0f) x = 120.0f;
    const float n = floorf(x), f = (x - n) * 0.693147181f;
    union { uint32_t i; float f; } u; u.i = (uint32_t)((int)n + 127) << 23;
    return u.f * (1.0f + f * (1.0f + f * (0.5f + f * (0.166666667f + f * (0.0416666667f + f * (0.00833333333f + f * 0.00138888889f))))));
}
static RS_CODE float rs_log(float x) {          // x > 0
    union { uint32_t i; float f; } u; u.f = x;
    int e = (int)(u.i >> 23) - 127; u.i = (u.i & 0x7FFFFFu) | 0x3F800000u;
    if (u.f > 1.41421356f) { u.f *= 0.5f; e++; }
    const float y = (u.f - 1.0f) / (u.f + 1.0f), z = y * y;
    return (float)e * 0.693147181f + 2.0f * y * (1.0f + z * (0.333333333f + z * (0.2f + z * (0.142857143f + z * 0.111111111f))));
}
static float rs_tan(float a) { const float c = cosf(a); return fabsf(c) > 1e-6f ? sinf(a) / c : 0; }

// ---------------------------------------------------------------- reading
enum { RE_NONE, RE_WHAT, RE_OPEN, RE_CLOSE, RE_NUMBER, RE_NAME, RE_OBJECTS, RE_MATERIALS, RE_LIGHTS, RE_NAMES, RE_DEEP, RE_END, RE_LONG, RE_COLOUR, RE_EMPTY, RE_PAREN, RE_SHAPE };
static const char *const rs_errs[] = { "", "not known here", "{ expected", "} expected", "a number expected", "this name is not declared", "more than 32 objects",
    "more than 32 textures", "more than 4 lights", "more than 48 names", "too deep inside", "#end is missing", "this loop does not end", "a colour expected", "no objects", ") or > expected", "a shape expected" };
static void rs_fail(rs_t *s, int e) { if (!s->err) { s->err = (uint8_t)e; s->err_at = s->tok_at; s->err_line = s->tok_line; } s->tok = 0; }
enum { RT_END, RT_NUM, RT_ID, RT_DIR, RT_STR };     // (else: the character itself)
static bool rs_letter(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static bool rs_digit(int c) { return c >= '0' && c <= '9'; }
static RS_CODE void rs_next(rs_t *s) {
    const char *const t = s->text; uint32_t p = s->at; const uint32_t e = s->end;
    if (s->err) { s->tok = RT_END; return; }
    for (;;) {                                  // blanks and remarks
        if (p < e && (uint8_t)t[p] <= ' ') { if (t[p] == '\n') s->line++; p++; }
        else if (p + 1 < e && t[p] == '/' && t[p + 1] == '/') { while (p < e && t[p] != '\n' && t[p] != '\r') p++; }
        else if (p + 1 < e && t[p] == '/' && t[p + 1] == '*') { p += 2; while (p + 1 < e && !(t[p] == '*' && t[p + 1] == '/')) { if (t[p] == '\n') s->line++; p++; } p += 2; }
        else break;
    }
    if (p > e) p = e;
    s->tok_at = p; s->tok_line = s->line;
    if (p >= e || !t[p] || t[p] == 26) { s->tok = RT_END; s->at = e; return; }
    int c = t[p];
    const bool dir = c == '#';
    if (dir) { p++; while (p < e && t[p] == ' ') p++; c = p < e ? t[p] : 0; }
    if (rs_letter(c)) {
        unsigned n = 0;
        while (p < e && (rs_letter(t[p]) || rs_digit(t[p]))) { if (n < sizeof s->id - 1) s->id[n++] = t[p]; p++; }
        s->id[n] = 0; s->tok = dir ? RT_DIR : RT_ID;
    } else if (rs_digit(c) || (c == '.' && p + 1 < e && rs_digit(t[p + 1]))) {
        float v = 0, k = 1; int x = 0;
        while (p < e && rs_digit(t[p])) v = v * 10.0f + (float)(t[p++] - '0');
        if (p < e && t[p] == '.') { p++; while (p < e && rs_digit(t[p])) { k *= 0.1f; v += k * (float)(t[p++] - '0'); } }
        if (p + 1 < e && (t[p] == 'e' || t[p] == 'E') && (rs_digit(t[p + 1]) || (p + 2 < e && (t[p + 1] == '-' || t[p + 1] == '+') && rs_digit(t[p + 2])))) {
            const bool neg = t[++p] == '-';
            if (!rs_digit(t[p])) p++;
            while (p < e && rs_digit(t[p])) x = x < 40 ? x * 10 + (t[p++] - '0') : (p++, x);
            while (x-- > 0) v = neg ? v * 0.1f : v < 1e30f ? v * 10.0f : v;
        }
        s->num = v; s->tok = RT_NUM;
    } else if (c == '"') {
        p++; while (p < e && t[p] != '"' && t[p] != '\n') p++;
        if (p < e) p++;
        s->tok = RT_STR;
    } else { s->tok = (uint8_t)(c < 16 ? '?' : c); p++; }
    s->at = p;
}
static bool rs_same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static bool rs_is(const rs_t *s, const char *w) { return s->tok == RT_ID && rs_same(s->id, w); }
static bool rs_word(rs_t *s, const char *w) { if (!rs_is(s, w)) return false; rs_next(s); return true; }
static bool rs_char(rs_t *s, int c) { if (s->tok != c) return false; rs_next(s); return true; }
static void rs_comma(rs_t *s) { rs_char(s, ','); }
static bool rs_open(rs_t *s) { if (rs_char(s, '{')) return true; rs_fail(s, RE_OPEN); return false; }
static int rs_find(const rs_t *s) { for (int i = s->nvar - 1; i >= 0; i--) if (rs_same(s->var[i].id, s->id)) return i; return -1; }
// past a block, its { read already
static RS_CODE void rs_skip(rs_t *s) { int n = 1; while (n && s->tok) { if (s->tok == '{') n++; else if (s->tok == '}') n--; rs_next(s); } }

static RS_CODE void rs_expr(rs_t *s, rs_val_t *o);
static float rs_rand(rs_t *s) { s->seed = s->seed * 1664525u + 1013904223u; return (float)(s->seed >> 8) / 16777216.0f; }
static const char *const rs_fns[] = { "sin", "cos", "tan", "sqrt", "abs", "int", "floor", "ceil", "radians", "degrees", "exp", "seed", "rand", "pow", "mod", "min", "max", "atan2", "vlength", "vnormalize" };
#define RS_PI 3.14159265f
static RS_CODE void rs_func(rs_t *s, int f, rs_val_t *o) {
    rs_val_t b; b.n = 1; b.v[0] = 0;
    rs_next(s);
    if (!rs_char(s, '(')) { rs_fail(s, RE_NUMBER); return; }
    rs_expr(s, o);
    if (f >= 13 && f <= 17) { rs_comma(s); rs_expr(s, &b); }
    if (!rs_char(s, ')')) { rs_fail(s, RE_PAREN); return; }
    float a = o->v[0]; const float c = b.v[0];
    if (f >= 18) {
        const float l = sqrtf(a * a + o->v[1] * o->v[1] + o->v[2] * o->v[2]);
        if (f == 18) { o->n = 1; o->v[0] = l; } else if (l > 0) for (int i = 0; i < 3; i++) o->v[i] /= l;
        return;
    }
    switch (f) {
    case 0: a = sinf(a); break;
    case 1: a = cosf(a); break;
    case 2: a = rs_tan(a); break;
    case 3: a = a > 0 ? sqrtf(a) : 0; break;
    case 4: a = fabsf(a); break;
    case 5: a = truncf(a); break;
    case 6: a = floorf(a); break;
    case 7: a = ceilf(a); break;
    case 8: a *= RS_PI / 180.0f; break;
    case 9: a *= 180.0f / RS_PI; break;
    case 10: a = rs_exp(a); break;
    case 11: s->seed = (uint32_t)(int32_t)(a < -1e9f ? -1e9f : a > 1e9f ? 1e9f : a) * 2654435761u + 1u; rs_rand(s); break;
    case 12: a = rs_rand(s); break;             // (one row of numbers for all: rand's own stream is not kept apart)
    case 13: a = a > 0 ? rs_exp(c * rs_log(a)) : 0; break;
    case 14: a = c != 0 ? a - c * truncf(a / c) : 0; break;
    case 15: a = a < c ? a : c; break;
    case 16: a = a > c ? a : c; break;
    case 17: a = atan2f(a, c); break;
    }
    o->n = 1; o->v[0] = a;
}
typedef struct { const char *id; float r, g, b; } rs_colour_t;
static const rs_colour_t rs_colours[] = { { "Red", 1, 0, 0 }, { "Green", 0, 1, 0 }, { "Blue", 0, 0, 1 }, { "Yellow", 1, 1, 0 }, { "Cyan", 0, 1, 1 }, { "Magenta", 1, 0, 1 }, { "White", 1, 1, 1 },
    { "Black", 0, 0, 0 }, { "Gray", .75f, .75f, .75f }, { "Grey", .75f, .75f, .75f }, { "Orange", 1, .5f, 0 }, { "Pink", .74f, .56f, .56f }, { "Brown", .65f, .16f, .16f }, { "Gold", .8f, .5f, .2f },
    { "Silver", .9f, .91f, .98f }, { "Copper", .72f, .45f, .2f }, { "SkyBlue", .2f, .6f, .8f }, { "Violet", .31f, .18f, .31f }, { "Navy", .14f, .14f, .56f } };
static RS_CODE void rs_unary(rs_t *s, rs_val_t *o) {
    o->n = 1; o->v[0] = 0;
    if (s->tok == '-' || s->tok == '+' || s->tok == '!') {
        const int c = s->tok; rs_next(s); rs_unary(s, o);
        if (c == '-') for (int i = 0; i < (o->n == 1 ? 1 : o->n); i++) o->v[i] = -o->v[i];
        if (c == '!') { o->n = 1; o->v[0] = o->v[0] == 0; }
        return;
    }
    if (s->tok == RT_NUM) { o->v[0] = s->num; rs_next(s); }
    else if (s->tok == '(' || s->tok == '<') {
        const bool vec = s->tok == '<';
        if (++s->deep > 7) { rs_fail(s, RE_DEEP); return; }
        rs_next(s);
        if (!vec) rs_expr(s, o);
        else {
            int n = 0;
            do { rs_val_t e; rs_expr(s, &e); if (n < 4) o->v[n] = e.v[0]; n++; } while (rs_char(s, ',') && !s->err);
            for (int i = n; i < 3; i++) o->v[i] = 0;
            if (n == 5) o->v[3] += 0;           // (rgbft: the filter's part)
            o->n = n >= 4 ? 4 : 3;
        }
        s->deep--;
        if (!rs_char(s, vec ? '>' : ')')) rs_fail(s, RE_PAREN);
    } else if (s->tok == RT_ID) {
        const char *const d = s->id;
        if (!d[1] && d[0] >= 'x' && d[0] <= 'z') { o->n = 3; for (int i = 0; i < 3; i++) o->v[i] = i == d[0] - 'x'; rs_next(s); return; }
        const int k = rs_find(s);
        if (k >= 0 && s->var[k].type <= 4) { o->n = s->var[k].type; for (int i = 0; i < 4; i++) o->v[i] = s->var[k].v[i]; rs_next(s); goto part; }
        if (rs_same(d, "pi")) { o->v[0] = RS_PI; rs_next(s); return; }
        if (rs_same(d, "clock")) { o->v[0] = s->clock; rs_next(s); return; }
        if (rs_same(d, "true") || rs_same(d, "on") || rs_same(d, "yes")) { o->v[0] = 1; rs_next(s); return; }
        if (rs_same(d, "false") || rs_same(d, "off") || rs_same(d, "no")) { rs_next(s); return; }
        for (unsigned i = 0; i < sizeof rs_fns / sizeof rs_fns[0]; i++) if (rs_same(d, rs_fns[i])) { rs_func(s, (int)i, o); return; }
        for (unsigned i = 0; i < sizeof rs_colours / sizeof rs_colours[0]; i++)
            if (rs_same(d, rs_colours[i].id)) { o->n = 3; o->v[0] = rs_colours[i].r; o->v[1] = rs_colours[i].g; o->v[2] = rs_colours[i].b; rs_next(s); return; }
        rs_fail(s, RE_NAME);
        return;
    } else { rs_fail(s, RE_NUMBER); return; }
part:
    if (s->tok == '.') {                        // a vector's x, y or z
        rs_next(s);
        const int c = s->tok == RT_ID && !s->id[1] ? s->id[0] : 0;
        if (o->n < 3 || c < 'x' || c > 'z') { rs_fail(s, RE_WHAT); return; }
        o->v[0] = o->v[c - 'x']; o->n = 1; rs_next(s);
    }
}
static RS_CODE void rs_apply(rs_val_t *a, const rs_val_t *b, int op) {
    const int n = a->n > b->n ? a->n : b->n;
    if (a->n == 1) for (int i = 1; i < 4; i++) a->v[i] = a->v[0];
    for (int i = 0; i < n; i++) {
        const float y = b->n == 1 ? b->v[0] : i < b->n ? b->v[i] : 0;
        float *const x = &a->v[i];
        switch (op) {
        case '+': *x += y; break;
        case '-': *x -= y; break;
        case '*': *x *= y; break;
        case '/': *x = y != 0 ? *x / y : 0; break;
        case '<': *x = *x < y; break;
        case '>': *x = *x > y; break;
        case '=': *x = *x == y; break;
        case 'l': *x = *x <= y; break;
        case 'g': *x = *x >= y; break;
        case 'n': *x = *x != y; break;
        case '&': *x = *x != 0 && y != 0; break;
        case '|': *x = *x != 0 || y != 0; break;
        }
    }
    a->n = (uint8_t)n;
}
// + - * / by their order (a > closes a vector: comparisons are rs_cond's)
static RS_CODE void rs_expr(rs_t *s, rs_val_t *o) {
    rs_val_t b, sum; int add = 0;
    rs_unary(s, o);
    while (!s->err) {
        const int c = s->tok;
        if (c == '*' || c == '/') { rs_next(s); rs_unary(s, &b); rs_apply(o, &b, c); continue; }
        if (add) { rs_apply(&sum, o, add); *o = sum; add = 0; }
        if (c != '+' && c != '-') break;
        rs_next(s); sum = *o; add = c; rs_unary(s, o);
    }
}
static RS_CODE float rs_cond(rs_t *s) {         // ( a < b & c > d ... )
    rs_val_t a, b; float all = 0; int join = 0;
    if (!rs_char(s, '(')) { rs_fail(s, RE_NUMBER); return 0; }
    do {
        rs_expr(s, &a);
        int c = s->tok;
        if (c == '<' || c == '>' || c == '=' || c == '!') {
            rs_next(s);
            if (rs_char(s, '=')) c = c == '<' ? 'l' : c == '>' ? 'g' : c == '!' ? 'n' : '=';
            rs_expr(s, &b); rs_apply(&a, &b, c);
        }
        const bool t = a.v[0] != 0;
        all = !join ? t : join == '&' ? (all != 0 && t) : (all != 0 || t);
        join = s->tok == '&' || s->tok == '|' ? s->tok : 0;
        if (join) rs_next(s);
    } while (join && !s->err);
    if (!rs_char(s, ')')) rs_fail(s, RE_PAREN);
    return all;
}
static RS_CODE float rs_number(rs_t *s) { rs_val_t v; rs_expr(s, &v); if (!s->err && v.n != 1) return v.v[0]; return v.v[0]; }
static RS_CODE void rs_vector(rs_t *s, float *o) { rs_val_t v; rs_expr(s, &v); for (int i = 0; i < 3; i++) o[i] = v.n == 1 ? v.v[0] : v.v[i]; }
// a colour: [color] [rgb rgbt rgbf] value, or red green blue; its transmit -> *t
static RS_CODE void rs_colour(rs_t *s, float *o, float *t) {
    rs_val_t v; bool any = false; float tr = 0;
    if (rs_word(s, "color") || rs_word(s, "colour")) {}
    o[0] = o[1] = o[2] = 0;
    while (!s->err) {
        if (rs_is(s, "red") || rs_is(s, "green") || rs_is(s, "blue")) { const int k = s->id[0] == 'r' ? 0 : s->id[0] == 'g' ? 1 : 2; rs_next(s); o[k] = rs_number(s); }
        else if (rs_is(s, "transmit") || rs_is(s, "filter")) { rs_next(s); tr = rs_number(s); }
        else if (!any) {
            const bool rgb = rs_word(s, "rgb") || rs_word(s, "rgbt") || rs_word(s, "rgbf") || rs_word(s, "rgbft") || rs_word(s, "srgb");
            if (!rgb && s->tok != RT_ID && s->tok != RT_NUM && s->tok != '<' && s->tok != '(') { rs_fail(s, RE_COLOUR); return; }
            rs_expr(s, &v);
            for (int i = 0; i < 3; i++) o[i] = v.n == 1 ? v.v[0] : v.v[i];
            if (v.n == 4) tr = v.v[3];
        } else break;
        any = true;
    }
    if (t) *t = tr < 0 ? 0 : tr > 1 ? 1 : tr;
}

static RS_CODE void rs_plain(rs_mat_t *m) {      // POV-Ray's own defaults
    memset(m, 0, sizeof *m);
    m->scale[0] = m->scale[1] = m->scale[2] = 1; m->amb = 0.1f; m->dif = 0.6f; m->psize = 40; m->ior = 1; m->bscale = 1;
}
static RS_CODE rs_mat_t *rs_newmat(rs_t *s) {
    if (s->nmat >= RS_MAT) { rs_fail(s, RE_MATERIALS); return &s->mat[RS_MAT - 1]; }
    rs_plain(&s->mat[s->nmat]);
    return &s->mat[s->nmat++];
}
static RS_CODE const rs_mat_t *rs_named(rs_t *s) {   // a declared texture's name here
    if (s->tok != RT_ID) return 0;
    const int k = rs_find(s);
    return k >= 0 && s->var[k].type == 10 ? &s->mat[s->var[k].at & (RS_MAT - 1)] : 0;
}
static RS_CODE void rs_pigment(rs_t *s, rs_mat_t *m) {
    if (!rs_open(s)) return;
    const rs_mat_t *k = rs_named(s);
    if (k) { memcpy(m, k, offsetof(rs_mat_t, amb)); m->pat = k->pat; m->axis = k->axis; rs_next(s); }
    static const char *const pats[] = { "checker", "gradient", "marble", "wood", "bozo", "granite", "agate" };
    int nc = 0;
    while (!s->err && s->tok != '}') {
        int p = -1;
        for (int i = 0; i < 7; i++) if (rs_is(s, pats[i])) p = i;
        if (p >= 0) {
            rs_next(s); m->pat = (uint8_t)(p < 5 ? RP_CHECKER + p : RP_BOZO); nc = 0;
            m->axis = p == 3 ? 2 : 0;
            m->c1[0] = m->c1[1] = m->c1[2] = 0; m->c2[0] = m->c2[1] = m->c2[2] = 1; m->t1 = m->t2 = 0;
            if (p == 0) { m->c1[2] = 1; m->c2[0] = m->c2[2] = 0; }
            if (p == 1) { float v[3]; rs_vector(s, v); m->axis = v[1] != 0 ? 1 : v[2] != 0 ? 2 : 0; }
        } else if (rs_word(s, "scale")) { float v[3]; rs_vector(s, v); for (int i = 0; i < 3; i++) if (v[i] != 0) m->scale[i] *= v[i]; }
        else if (rs_word(s, "translate")) { float v[3]; rs_vector(s, v); for (int i = 0; i < 3; i++) m->off[i] += v[i]; }
        else if (rs_word(s, "rotate")) { float v[3]; rs_vector(s, v); if (m->pat == RP_WOOD || m->pat == RP_MARBLE || m->pat == RP_GRADIENT) m->axis = v[0] != 0 ? (m->axis == 0 ? 0 : 3 - m->axis) : v[1] != 0 ? (m->axis == 1 ? 1 : 2 - m->axis) : m->axis == 2 ? 2 : 1 - m->axis; }   // (by quarters)
        else if (rs_word(s, "turbulence")) m->turb = rs_number(s);
        else if (rs_word(s, "color_map") || rs_word(s, "colour_map")) {
            if (!rs_open(s)) return;
            for (int n = 0; !s->err && rs_char(s, '['); n++) {
                rs_number(s); rs_comma(s);
                rs_colour(s, n ? m->c2 : m->c1, n ? &m->t2 : &m->t1);
                while (s->tok && s->tok != ']') { rs_comma(s); if (s->tok == ']') break; if (s->tok == RT_NUM) rs_number(s); else rs_colour(s, m->c2, &m->t2); }
                rs_char(s, ']');
            }
            if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
        } else if (rs_word(s, "transmit") || rs_word(s, "filter")) m->t1 = m->t2 = rs_number(s);
        else {
            rs_colour(s, nc ? m->c2 : m->c1, nc ? &m->t2 : &m->t1); nc++; rs_comma(s);
        }
    }
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static RS_CODE void rs_finish(rs_t *s, rs_mat_t *m) {
    if (!rs_open(s)) return;
    const rs_mat_t *k = rs_named(s);
    if (k) { m->amb = k->amb; m->dif = k->dif; m->phong = k->phong; m->psize = k->psize; m->refl = k->refl; rs_next(s); }
    float v[3];
    while (!s->err && s->tok != '}') {
        if (rs_word(s, "ambient")) { rs_vector(s, v); m->amb = (v[0] + v[1] + v[2]) / 3.0f; }
        else if (rs_word(s, "diffuse")) m->dif = rs_number(s);
        else if (rs_word(s, "phong_size")) m->psize = rs_number(s);
        else if (rs_word(s, "phong")) m->phong = rs_number(s);
        else if (rs_word(s, "specular")) { m->phong = rs_number(s); m->psize = 12; }
        else if (rs_word(s, "roughness")) { const float r = rs_number(s); m->psize = r > 0.0005f ? 0.25f / r : 500.0f; }
        else if (rs_word(s, "reflection")) {
            const bool in = rs_char(s, '{');
            rs_colour(s, v, 0); m->refl = (v[0] + v[1] + v[2]) / 3.0f;
            if (in) { rs_comma(s); if (s->tok != '}') { if (s->tok == RT_ID) rs_next(s); else rs_colour(s, v, 0); } while (s->tok && s->tok != '}') rs_next(s); rs_char(s, '}'); }
        } else if (rs_word(s, "metallic")) { if (s->tok == RT_NUM) rs_next(s); }
        else rs_fail(s, RE_WHAT);
    }
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static RS_CODE void rs_normal(rs_t *s, rs_mat_t *m) {
    if (!rs_open(s)) return;
    float v[3];
    while (!s->err && s->tok != '}') {
        if (rs_is(s, "bumps") || rs_is(s, "ripples") || rs_is(s, "waves") || rs_is(s, "wrinkles") || rs_is(s, "dents")) {
            m->ripples = rs_is(s, "ripples") || rs_is(s, "waves"); rs_next(s); m->bump = 0.5f;
            if (s->tok != '}' && s->tok != RT_ID) { rs_comma(s); m->bump = rs_number(s); }
        } else if (rs_word(s, "scale")) { rs_vector(s, v); if (v[0] > 0) m->bscale *= v[0]; }
        else rs_fail(s, RE_WHAT);
    }
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static RS_CODE void rs_interior(rs_t *s, rs_mat_t *m) {
    if (!rs_open(s)) return;
    while (!s->err && s->tok != '}') { if (rs_word(s, "ior")) m->ior = rs_number(s); else rs_fail(s, RE_WHAT); }
    if (m->ior < 0.2f) m->ior = 1;
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
// texture { } or one of its parts, if one is here
static RS_CODE bool rs_surface(rs_t *s, rs_mat_t *m) {
    if (rs_word(s, "pigment")) rs_pigment(s, m);
    else if (rs_word(s, "finish")) rs_finish(s, m);
    else if (rs_word(s, "normal")) rs_normal(s, m);
    else if (rs_word(s, "interior")) rs_interior(s, m);
    else if (rs_word(s, "texture") || rs_word(s, "material")) {
        if (!rs_open(s)) return true;
        if (++s->deep > 7) { rs_fail(s, RE_DEEP); return true; }
        while (!s->err && s->tok != '}') {
            const rs_mat_t *k = rs_named(s);
            if (k) { *m = *k; rs_next(s); }
            else if (rs_word(s, "scale")) { float v[3]; rs_vector(s, v); for (int i = 0; i < 3; i++) if (v[i] != 0) m->scale[i] *= v[i]; }
            else if (!rs_surface(s, m)) rs_fail(s, RE_WHAT);
        }
        s->deep--;
        if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
    } else return false;
    return true;
}
static RS_CODE void rs_turn(float *p, const float *deg) {    // about x, then y, then z
    for (int a = 0; a < 3; a++) {
        if (deg[a] == 0) continue;
        const float c = cosf(deg[a] * (RS_PI / 180.0f)), k = sinf(deg[a] * (RS_PI / 180.0f));
        const int i = (a + 1) % 3, j = (a + 2) % 3;
        const float u = p[i] * c - p[j] * k, v = p[i] * k + p[j] * c;
        p[i] = u; p[j] = v;
    }
}
static RS_CODE void rs_move(rs_t *s, rs_obj_t *b, int what, const float *v) {    // 0 translate, 1 rotate, 2 scale
    float *const f = b->f;
    if (b->kind == RS_PLANE) {
        if (what == 0) f[3] += rtv_dot(f, v);
        else if (what == 1) rs_turn(f, v);
        else f[3] *= f[0] != 0 ? v[0] : f[1] != 0 ? v[1] : v[2];
        return;
    }
    if (what == 0) for (int i = 0; i < 3; i++) f[i] += v[i];
    else if (what == 1) {
        rs_turn(f, v);
        if (b->kind != RS_SPHERE) { if (b->kind == RS_BOX) { rs_turn(f + 6, v); rs_turn(f + 9, v); f[12] = 0; } else { rs_turn(f + 3, v); if (b->kind == RS_TRI) rs_turn(f + 6, v); } }
    } else {
        for (int i = 0; i < 3; i++) f[i] *= v[i];
        const float k = (fabsf(v[0]) + fabsf(v[1]) + fabsf(v[2])) / 3.0f;     // (round things stay round)
        if (b->kind == RS_SPHERE) f[3] *= k;
        else if (b->kind == RS_BOX) for (int i = 0; i < 3; i++) f[3 + i] *= f[12] != 0 ? fabsf(v[i]) : k;
        else if (b->kind == RS_TRI) for (int i = 0; i < 3; i++) { f[3 + i] *= v[i]; f[6 + i] *= v[i]; }
        else if (b->kind == RS_CYL) {
            float a[3] = { f[3] * v[0], f[4] * v[1], f[5] * v[2] }; const float l = sqrtf(rtv_dot(a, a));
            float across = 0, n = 0;
            for (int i = 0; i < 3; i++) { const float w = 1.0f - f[3 + i] * f[3 + i]; across += w * fabsf(v[i]); n += w; }
            across /= n;
            if (l > 0) { for (int i = 0; i < 3; i++) f[3 + i] = a[i] / l; f[6] *= l; }
            f[7] *= across; f[8] *= across;
        } else { f[6] *= k; f[7] *= k; }
    }
    (void)s;
}
static bool rs_shape(rs_t *s, bool must);
static RS_CODE void rs_mods(rs_t *s, int first) {    // what follows a shape's numbers, for objects first..
    rs_mat_t *m = 0; int mi = 0; float v[3];
    while (!s->err && s->tok != '}') {
        const int what = rs_is(s, "translate") ? 0 : rs_is(s, "rotate") ? 1 : rs_is(s, "scale") ? 2 : -1;
        if (what >= 0) {
            rs_next(s); rs_vector(s, v);
            if (what == 2) for (int i = 0; i < 3; i++) if (v[i] == 0) v[i] = 1;
            for (int i = first; i < s->nobj; i++) rs_move(s, &s->obj[i], what, v);
            if (m) for (int i = 0; i < 3; i++) { if (what == 0) m->off[i] += v[i]; else if (what == 2) { m->scale[i] *= v[i]; m->off[i] *= v[i]; } }
            continue;
        }
        if (rs_word(s, "no_shadow") || rs_word(s, "open") || rs_word(s, "hollow") || rs_word(s, "smooth")) { if (s->tok == RT_ID && (rs_is(s, "on") || rs_is(s, "off"))) rs_next(s); continue; }
        if (!m) {
            const int had = s->nmat; m = rs_newmat(s); mi = had < RS_MAT ? had : RS_MAT - 1;
            if (s->nobj > first && s->obj[first].set == 2) *m = s->mat[s->obj[first].mat];
        }
        if (!rs_surface(s, m)) { rs_fail(s, RE_WHAT); return; }
    }
    if (m) for (int i = first; i < s->nobj; i++) if (!s->obj[i].set || i == first + 0) { if (s->obj[i].set && s->nobj - first > 1) continue; s->obj[i].mat = (uint8_t)mi; s->obj[i].set = 1; }
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static const char *const rs_shapes[] = { "sphere", "box", "plane", "cylinder", "cone", "torus", "disc", "triangle", "union", "merge", "object" };
static RS_CODE void rs_make(rs_t *s, int k) {        // one shape's numbers, its { read
    if (s->nobj >= RS_OBJ) { rs_fail(s, RE_OBJECTS); return; }
    rs_obj_t *const b = &s->obj[s->nobj]; float *const f = b->f; float u[3], v[3];
    memset(b, 0, sizeof *b);
    switch (k) {
    case 0: b->kind = RS_SPHERE; rs_vector(s, f); rs_comma(s); f[3] = rs_number(s); break;
    case 1:
        b->kind = RS_BOX; rs_vector(s, u); rs_comma(s); rs_vector(s, v);
        for (int i = 0; i < 3; i++) { f[i] = (u[i] + v[i]) * 0.5f; f[3 + i] = fabsf(v[i] - u[i]) * 0.5f; }
        f[6] = 1; f[10] = 1; f[12] = 1;
        break;
    case 2: b->kind = RS_PLANE; rs_vector(s, f); rs_comma(s); f[3] = rs_number(s); if (rtv_dot(f, f) > 0) rtv_norm(f); break;
    case 3: case 4: {
        b->kind = RS_CYL; rs_vector(s, f); rs_comma(s);
        if (k == 4) { f[7] = rs_number(s); rs_comma(s); }
        rs_vector(s, v); rs_comma(s); f[8] = rs_number(s); if (k == 3) f[7] = f[8];
        for (int i = 0; i < 3; i++) f[3 + i] = v[i] - f[i];
        f[6] = sqrtf(rtv_dot(f + 3, f + 3));
        if (f[6] > 0) rtv_norm(f + 3); else f[4] = 1;
        break;
    }
    case 5: b->kind = RS_TORUS; f[6] = rs_number(s); rs_comma(s); f[7] = rs_number(s); f[4] = 1; break;
    case 6: b->kind = RS_DISC; rs_vector(s, f); rs_comma(s); rs_vector(s, f + 3); if (rtv_dot(f + 3, f + 3) > 0) rtv_norm(f + 3); rs_comma(s); f[6] = rs_number(s); if (rs_char(s, ',')) rs_number(s); break;
    case 7:
        b->kind = RS_TRI; rs_vector(s, f); rs_comma(s); rs_vector(s, u); rs_comma(s); rs_vector(s, v);
        for (int i = 0; i < 3; i++) { f[3 + i] = u[i] - f[i]; f[6 + i] = v[i] - f[i]; }
        break;
    }
    if (!s->err) s->nobj++;
}
static RS_CODE bool rs_shape(rs_t *s, bool must) {
    int k = -1;
    if (s->tok == RT_ID) for (int i = 0; i < 11; i++) if (rs_same(s->id, rs_shapes[i])) k = i;
    if (k < 0) { if (must) rs_fail(s, RE_SHAPE); return false; }
    rs_next(s);
    if (!rs_open(s)) return true;
    if (++s->deep > 4) { rs_fail(s, RE_DEEP); return true; }
    const int first = s->nobj;
    if (k < 8) rs_make(s, k);
    else if (k < 10) while (!s->err && rs_shape(s, false)) {}
    else {                                      // object { Name ..}: its text read again
        const int n = s->tok == RT_ID ? rs_find(s) : -1;
        if (n >= 0 && s->var[n].type == 11) {
            const uint32_t at = s->at; const uint16_t line = s->line;
            s->at = s->var[n].at; s->line = s->var[n].line; rs_next(s);
            rs_shape(s, true);
            if (!s->err) { s->at = at; s->line = line; rs_next(s); }
        } else if (!rs_shape(s, false)) rs_fail(s, RE_NAME);
    }
    if (!s->err) rs_mods(s, first);
    s->deep--;
    return true;
}
static RS_CODE void rs_camera(rs_t *s) {
    float v[3];
    if (!rs_open(s)) return;
    while (!s->err && s->tok != '}') {
        if (rs_word(s, "location")) rs_vector(s, s->loc);
        else if (rs_word(s, "look_at")) rs_vector(s, s->look);
        else if (rs_word(s, "angle")) { const float a = rs_number(s); s->tanh = a > 0 && a < 175.0f ? rs_tan(a * (RS_PI / 360.0f)) : 0; }
        else if (rs_word(s, "right") || rs_word(s, "up") || rs_word(s, "sky") || rs_word(s, "direction")) rs_vector(s, v);
        else if (rs_word(s, "perspective")) {}
        else rs_fail(s, RE_WHAT);
    }
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static RS_CODE void rs_lamp(rs_t *s) {
    float v[3];
    if (!rs_open(s)) return;
    if (s->nlight >= RS_LIGHT) { rs_fail(s, RE_LIGHTS); return; }
    rs_light_t *const l = &s->light[s->nlight];
    memset(l, 0, sizeof *l); l->c[0] = l->c[1] = l->c[2] = 1;
    rs_vector(s, l->p); rs_comma(s);
    while (!s->err && s->tok != '}') {
        if (rs_word(s, "shadowless")) l->dark = 1;
        else if (rs_word(s, "area_light")) {
            rs_vector(s, v); l->soft = sqrtf(rtv_dot(v, v)); rs_comma(s); rs_vector(s, v); rs_comma(s); rs_number(s); rs_comma(s); rs_number(s);
        } else if (rs_word(s, "adaptive")) rs_number(s);
        else if (rs_word(s, "jitter") || rs_word(s, "circular") || rs_word(s, "orient")) {}
        else if (rs_word(s, "translate")) { rs_vector(s, v); for (int i = 0; i < 3; i++) l->p[i] += v[i]; }
        else { rs_colour(s, l->c, 0); if (s->tok == '*') { rs_next(s); const float k = rs_number(s); for (int i = 0; i < 3; i++) l->c[i] *= k; } }
    }
    if (!s->err) s->nlight++;
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static RS_CODE void rs_skyblock(rs_t *s) {
    if (!rs_open(s)) return;
    rs_mat_t m; rs_plain(&m);
    while (!s->err && s->tok != '}') if (!rs_surface(s, &m)) rs_fail(s, RE_WHAT);
    for (int i = 0; i < 3; i++) { s->sky1[i] = m.c1[i]; s->sky2[i] = m.pat ? m.c2[i] : m.c1[i]; }
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static RS_CODE void rs_fogblock(rs_t *s) {
    float v[3];
    if (!rs_open(s)) return;
    s->fog = 50; s->fogc[0] = s->fogc[1] = s->fogc[2] = 0.7f;
    while (!s->err && s->tok != '}') {
        if (rs_word(s, "distance")) s->fog = rs_number(s);
        else if (rs_word(s, "fog_type") || rs_word(s, "fog_offset") || rs_word(s, "fog_alt")) rs_vector(s, v);
        else rs_colour(s, s->fogc, 0);
    }
    if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE);
}
static RS_CODE void rs_put(rs_t *s, int k, const rs_val_t *v) { for (int i = 0; i < 4; i++) s->var[k].v[i] = v->n == 1 && i ? 0 : v->v[i]; s->var[k].type = v->n; }
static RS_CODE int rs_name(rs_t *s) {           // the name here -> its place (a new one's when it has none)
    if (s->tok != RT_ID) { rs_fail(s, RE_NAME); return 0; }
    int k = rs_find(s);
    if (k < 0) {
        if (s->nvar >= RS_VAR) { rs_fail(s, RE_NAMES); return 0; }
        k = s->nvar++; memcpy(s->var[k].id, s->id, sizeof s->id); s->var[k].type = 1; s->var[k].v[0] = 0;
    }
    rs_next(s);
    return k;
}
static RS_CODE void rs_declare(rs_t *s) {
    const int k = rs_name(s);
    if (s->err) return;
    if (!rs_char(s, '=')) { rs_fail(s, RE_WHAT); return; }
    if (s->tok == RT_ID) {
        for (int i = 0; i < 11; i++) if (rs_same(s->id, rs_shapes[i])) {
            s->var[k].type = 11; s->var[k].at = s->tok_at; s->var[k].line = s->tok_line;
            rs_next(s); if (rs_open(s)) rs_skip(s);
            return;
        }
        if (rs_is(s, "texture") || rs_is(s, "material") || rs_is(s, "pigment") || rs_is(s, "finish") || rs_is(s, "normal") || rs_is(s, "interior")) {
            const int at = s->nmat; rs_mat_t *const m = rs_newmat(s);
            if (s->err) return;
            rs_surface(s, m); s->var[k].type = 10; s->var[k].at = (uint32_t)at;
            return;
        }
        if (rs_is(s, "color") || rs_is(s, "colour") || rs_is(s, "rgb") || rs_is(s, "rgbt") || rs_is(s, "rgbf")) {
            rs_val_t v; v.n = 4; rs_colour(s, v.v, &v.v[3]); rs_put(s, k, &v); return;
        }
    }
    rs_val_t v; rs_expr(s, &v); if (!s->err) rs_put(s, k, &v);
}
static RS_CODE void rs_pass(rs_t *s, bool stop_else) {  // to this #if's or loop's #end (or #else)
    int n = 1;
    while (s->tok) {
        if (s->tok == RT_DIR) {
            if (rs_same(s->id, "if") || rs_same(s->id, "while") || rs_same(s->id, "for") || rs_same(s->id, "ifdef") || rs_same(s->id, "ifndef")) n++;
            else if (rs_same(s->id, "end")) { if (!--n) { rs_next(s); return; } }
            else if (n == 1 && stop_else && rs_same(s->id, "else")) {
                rs_next(s);
                if (s->nloop >= RS_LOOP) { rs_fail(s, RE_DEEP); return; }
                s->loop[s->nloop++].kind = 0;
                return;
            }
        }
        rs_next(s);
    }
    rs_fail(s, RE_END);
}
static RS_CODE void rs_directive(rs_t *s) {
    if (rs_same(s->id, "declare") || rs_same(s->id, "local")) { rs_next(s); rs_declare(s); return; }
    if (rs_same(s->id, "include")) { rs_next(s); if (s->tok == RT_STR) rs_next(s); return; }
    if (rs_same(s->id, "version") || rs_same(s->id, "default")) { rs_next(s); if (s->tok == '{') { rs_next(s); rs_skip(s); } else rs_number(s); return; }
    const int kind = rs_same(s->id, "while") ? 1 : rs_same(s->id, "for") ? 2 : 0;
    if (kind || rs_same(s->id, "if")) {
        if (s->nloop >= RS_LOOP) { rs_fail(s, RE_DEEP); return; }
        rs_loop_t *const l = &s->loop[s->nloop];
        l->kind = (uint8_t)kind; l->at = s->at; l->line = s->line; rs_next(s);
        bool go;
        if (kind == 2) {                        // #for (Name, from, to [, step])
            rs_val_t v;
            if (!rs_char(s, '(')) { rs_fail(s, RE_NUMBER); return; }
            const int k = rs_name(s); rs_comma(s); rs_expr(s, &v); rs_comma(s); l->to = rs_number(s); l->step = 1;
            if (rs_char(s, ',')) l->step = rs_number(s);
            l->var = (uint8_t)k; l->at = s->at; l->line = s->line;       // (after the bracket)
            if (s->tok != ')') { rs_fail(s, RE_PAREN); return; }
            rs_next(s); rs_put(s, k, &v);
            go = l->step > 0 ? v.v[0] <= l->to + 1e-5f : l->step < 0 && v.v[0] >= l->to - 1e-5f;
        } else go = rs_cond(s) != 0;
        if (s->err) return;
        if (go) s->nloop++; else rs_pass(s, kind == 0);
        return;
    }
    if (rs_same(s->id, "else")) { if (s->nloop && !s->loop[s->nloop - 1].kind) { s->nloop--; rs_next(s); rs_pass(s, false); return; } rs_fail(s, RE_WHAT); return; }
    if (rs_same(s->id, "end")) {
        if (!s->nloop) { rs_fail(s, RE_WHAT); return; }
        rs_loop_t *const l = &s->loop[s->nloop - 1];
        const uint32_t at = s->at; const uint16_t line = s->line;
        bool go = false;
        if (l->kind) {
            if (++s->seed, ++s->again == 0) {}
            s->at = l->at; s->line = l->line; rs_next(s);
            if (l->kind == 1) go = rs_cond(s) != 0;
            else { float *const v = &s->var[l->var].v[0]; *v += l->step; go = l->step > 0 ? *v <= l->to + 1e-5f : *v >= l->to - 1e-5f; }
        }
        if (s->err) return;
        if (!go) { s->nloop--; s->at = at; s->line = line; rs_next(s); }
        return;
    }
    rs_fail(s, RE_WHAT);
}
// the text at t, n characters -> the scene; its error's number (0: none)
static RS_CODE int rs_read(const uint8_t *t, uint32_t n, float clock) {
    rs_t *const s = RS;
    s->text = (const char *)t; s->at = 0; s->end = n; s->line = 1; s->err = 0; s->deep = s->nvar = s->nloop = 0; s->again = 0; s->seed = 1; s->clock = clock;
    s->nobj = s->nlight = 0; s->nmat = 1; rs_plain(&s->mat[0]);
    for (int i = 0; i < 3; i++) s->sky1[i] = s->sky2[i] = s->loc[i] = s->look[i] = 0;
    s->look[2] = 1; s->tanh = 0; s->fog = 0;
    uint32_t turns = 0;
    rs_next(s);
    while (s->tok && !s->err) {
        if (++turns > 20000) { rs_fail(s, RE_LONG); break; }
        s->deep = 0;
        if (s->tok == RT_DIR) rs_directive(s);
        else if (s->tok == ';') rs_next(s);
        else if (rs_word(s, "camera")) rs_camera(s);
        else if (rs_word(s, "light_source")) rs_lamp(s);
        else if (rs_word(s, "background")) { if (rs_open(s)) { rs_colour(s, s->sky1, 0); for (int i = 0; i < 3; i++) s->sky2[i] = s->sky1[i]; if (!rs_char(s, '}')) rs_fail(s, RE_CLOSE); } }
        else if (rs_word(s, "sky_sphere")) rs_skyblock(s);
        else if (rs_word(s, "fog")) rs_fogblock(s);
        else if (rs_word(s, "global_settings")) { if (rs_open(s)) rs_skip(s); }
        else if (!rs_shape(s, false)) rs_fail(s, RE_WHAT);
    }
    if (!s->err && s->nloop) rs_fail(s, RE_END);
    if (!s->err && !s->nobj) rs_fail(s, RE_EMPTY);
    return s->err;
}

// ---------------------------------------------------------------- tracing
static const rs_t *rs_s;                            // (while a picture is traced)
static const rs_obj_t *rs_o;                    // its objects: in SRAM when there is room
#define RS_NEAR 0.002f
// the ray o + t d with object b: the first t past RS_NEAR and before max, else 0
static float rs_meet(const rs_obj_t *b, const float *o, const float *d, float max) {
    const float *const f = b->f;
    rt_band_tests++;
    if (b->kind == RS_PLANE) {
        const float dn = rtv_dot(f, d);
        if (fabsf(dn) < 1e-6f) return 0;
        const float t = (f[3] - rtv_dot(f, o)) / dn;
        return t > RS_NEAR && t < max ? t : 0;
    }
    const float q[3] = { o[0] - f[0], o[1] - f[1], o[2] - f[2] };
    switch (b->kind) {
    case RS_SPHERE: {
        const float k = rtv_dot(d, q), c = rtv_dot(q, q) - f[3] * f[3], z = k * k - c;
        if (z <= 0) return 0;
        const float r = sqrtf(z);
        float t = -k - r;
        if (t <= RS_NEAR) t = -k + r;
        return t > RS_NEAR && t < max ? t : 0;
    }
    case RS_BOX: {
        float lo = -1e30f, hi = 1e30f, az[3];
        if (f[12] == 0) rtv_cross(az, f + 6, f + 9);
        for (int i = 0; i < 3; i++) {
            const float *const a = i == 2 ? az : f + 6 + 3 * i;
            const float p = f[12] != 0 ? q[i] : rtv_dot(q, a), v = f[12] != 0 ? d[i] : rtv_dot(d, a);
            if (fabsf(v) < 1e-8f) { if (fabsf(p) > f[3 + i]) return 0; continue; }
            const float w = 1.0f / v;
            float t0 = (-f[3 + i] - p) * w, t1 = (f[3 + i] - p) * w;
            if (t0 > t1) { const float x = t0; t0 = t1; t1 = x; }
            if (t0 > lo) lo = t0;
            if (t1 < hi) hi = t1;
            if (lo > hi) return 0;
        }
        const float t = lo > RS_NEAR ? lo : hi;
        return t > RS_NEAR && t < max ? t : 0;
    }
    case RS_CYL: {
        const float *const a = f + 3; const float len = f[6], k = (f[8] - f[7]) / len;
        const float da = rtv_dot(d, a), qa = rtv_dot(q, a), r0 = f[7] + k * qa, dr = k * da;
        const float A = 1.0f - da * da - dr * dr, B = rtv_dot(d, q) - da * qa - r0 * dr, C = rtv_dot(q, q) - qa * qa - r0 * r0;
        float best = max; bool hit = false;
        if (fabsf(A) > 1e-7f) {
            const float z = B * B - A * C;
            if (z > 0) {
                const float r = sqrtf(z);
                for (int i = 0; i < 2; i++) {
                    const float t = (i ? -B + r : -B - r) / A, h = qa + da * t;
                    if (t > RS_NEAR && t < best && h >= 0 && h <= len) { best = t; hit = true; }
                }
            }
        }
        if (fabsf(da) > 1e-7f) for (int i = 0; i < 2; i++) {     // the ends
            const float t = ((i ? len : 0) - qa) / da, r = f[7 + i];
            if (t <= RS_NEAR || t >= best) continue;
            const float p[3] = { q[0] + d[0] * t, q[1] + d[1] * t, q[2] + d[2] * t }; const float h = i ? len : 0;
            if (rtv_dot(p, p) - h * h <= r * r) { best = t; hit = true; }
        }
        return hit ? best : 0;
    }
    case RS_TORUS: {                            // in steps as long as the way to its surface
        const float *const a = f + 3; const float R = f[6], r = f[7], all = R + r;
        const float k = rtv_dot(d, q), c = rtv_dot(q, q), z = k * k - c + all * all;
        if (z <= 0) return 0;
        const float w = sqrtf(z), end = -k + w < max ? -k + w : max, eps = r * 0.004f, da = rtv_dot(d, a), qa = rtv_dot(q, a);
        float t = -k - w; bool away;
        if (t < RS_NEAR) { t = RS_NEAR; away = false; } else away = true;
        for (int i = 0; i < 90 && t < end; i++) {
            const float h = qa + da * t, m = c + t * (2.0f * k + t) - h * h, l = sqrtf(m > 0 ? m : 0) - R;
            const float s = fabsf(sqrtf(l * l + h * h) - r);
            if (s < eps) { if (away) return t; t += eps * 3.0f; } else { if (s > eps * 2.0f) away = true; t += s; }
        }
        return 0;
    }
    case RS_DISC: {
        const float dn = rtv_dot(f + 3, d);
        if (fabsf(dn) < 1e-6f) return 0;
        const float t = -rtv_dot(f + 3, q) / dn;
        if (t <= RS_NEAR || t >= max) return 0;
        const float p[3] = { q[0] + d[0] * t, q[1] + d[1] * t, q[2] + d[2] * t };
        return rtv_dot(p, p) <= f[6] * f[6] ? t : 0;
    }
    case RS_TRI: {
        float h[3], g[3]; rtv_cross(h, d, f + 6);
        const float a = rtv_dot(f + 3, h);
        if (fabsf(a) < 1e-9f) return 0;
        const float i = 1.0f / a, u = rtv_dot(q, h) * i;
        if (u < 0 || u > 1) return 0;
        rtv_cross(g, q, f + 3);
        const float v = rtv_dot(d, g) * i;
        if (v < 0 || u + v > 1) return 0;
        const float t = rtv_dot(f + 6, g) * i;
        return t > RS_NEAR && t < max ? t : 0;
    }
    }
    return 0;
}
static RS_CODE void rs_facing(const rs_obj_t *b, const float *p, float *n) {    // the surface's direction at p
    const float *const f = b->f; const float q[3] = { p[0] - f[0], p[1] - f[1], p[2] - f[2] };
    switch (b->kind) {
    case RS_PLANE: n[0] = f[0]; n[1] = f[1]; n[2] = f[2]; return;
    case RS_DISC: n[0] = f[3]; n[1] = f[4]; n[2] = f[5]; return;
    case RS_TRI: rtv_cross(n, f + 3, f + 6); break;
    case RS_SPHERE: n[0] = q[0]; n[1] = q[1]; n[2] = q[2]; break;
    case RS_BOX: {
        float az[3]; int best = 0; float bd = 1e30f, s = 1;
        rtv_cross(az, f + 6, f + 9);
        for (int i = 0; i < 3; i++) { const float h = rtv_dot(q, i == 2 ? az : f + 6 + 3 * i), e = fabsf(f[3 + i] - fabsf(h)); if (e < bd) { bd = e; best = i; s = h < 0 ? -1.0f : 1.0f; } }
        const float *const a = best == 2 ? az : f + 6 + 3 * best;
        for (int i = 0; i < 3; i++) n[i] = a[i] * s;
        return;
    }
    case RS_CYL: {
        const float *const a = f + 3; const float h = rtv_dot(q, a), k = (f[8] - f[7]) / f[6], r = f[7] + k * h;
        const float c2 = rtv_dot(q, q) - h * h, e = 0.001f + 0.0005f * f[6];
        const bool side = c2 > r * r * 0.998f;
        if (!side && h < e) { for (int i = 0; i < 3; i++) n[i] = -a[i]; return; }
        if (!side && h > f[6] - e) { for (int i = 0; i < 3; i++) n[i] = a[i]; return; }
        for (int i = 0; i < 3; i++) n[i] = q[i] - a[i] * (h + k * r);
        break;
    }
    case RS_TORUS: {
        const float *const a = f + 3; const float h = rtv_dot(q, a); float c[3];
        for (int i = 0; i < 3; i++) c[i] = q[i] - a[i] * h;
        const float l = sqrtf(rtv_dot(c, c)), k = l > 1e-6f ? f[6] / l : 0;
        for (int i = 0; i < 3; i++) n[i] = q[i] - c[i] * k;
        break;
    }
    }
    rtv_norm(n);
}
static float rs_dice(int x, int y, int z) {
    uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u;
    h = (h ^ h >> 13) * 0x5BD1E995u; h ^= h >> 15;
    return (float)(h & 0xFFFF) * (1.0f / 65535.0f);
}
static RS_CODE float rs_noise(const float *p) {      // 0-1, smooth, about 1 long
    const float fx = floorf(p[0]), fy = floorf(p[1]), fz = floorf(p[2]);
    float u = p[0] - fx, v = p[1] - fy, w = p[2] - fz; const int x = (int)fx, y = (int)fy, z = (int)fz;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v); w = w * w * (3 - 2 * w);
    float s[2];
    for (int k = 0; k < 2; k++) {
        const float a = rs_dice(x, y, z + k), b = rs_dice(x + 1, y, z + k), c = rs_dice(x, y + 1, z + k), d = rs_dice(x + 1, y + 1, z + k);
        const float e = a + (b - a) * u, g = c + (d - c) * u;
        s[k] = e + (g - e) * v;
    }
    return s[0] + (s[1] - s[0]) * w;
}
static RS_CODE float rs_rough(const float *p) {      // three sizes of it: -1 to 1
    const float a[3] = { p[0] * 2.03f, p[1] * 2.03f, p[2] * 2.03f }, b[3] = { p[0] * 4.1f, p[1] * 4.1f, p[2] * 4.1f };
    return (rs_noise(p) * 0.57f + rs_noise(a) * 0.28f + rs_noise(b) * 0.15f) * 2.0f - 1.0f;
}
static RS_CODE float rs_pigment_at(const rs_mat_t *m, const float *at, float *c) {   // -> how much comes through
    float p[3], k = 0;
    if (!m->pat) { c[0] = m->c1[0]; c[1] = m->c1[1]; c[2] = m->c1[2]; return m->t1; }
    for (int i = 0; i < 3; i++) p[i] = (at[i] - m->off[i]) / m->scale[i];
    if (m->turb != 0) { const float t = rs_rough(p) * m->turb; p[0] += t; p[1] += t; p[2] += t; }
    const int a = m->axis;
    switch (m->pat) {
    case RP_CHECKER: k = (float)(((int)floorf(p[0] + 0.0005f) + (int)floorf(p[1] + 0.0005f) + (int)floorf(p[2] + 0.0005f)) & 1); break;
    case RP_GRADIENT: k = p[a] - floorf(p[a]); break;
    case RP_MARBLE: k = p[a] - floorf(p[a]); k = k < 0.5f ? k * 2.0f : 2.0f - k * 2.0f; break;
    case RP_WOOD: { const float u = p[(a + 1) % 3], v = p[(a + 2) % 3], r = sqrtf(u * u + v * v); k = r - floorf(r); k = k < 0.5f ? k * 2.0f : 2.0f - k * 2.0f; break; }
    case RP_BOZO: k = (rs_noise(p) - 0.2f) * 1.6f; k = k < 0 ? 0 : k > 1 ? 1 : k; break;
    }
    for (int i = 0; i < 3; i++) c[i] = m->c1[i] + (m->c2[i] - m->c1[i]) * k;
    return m->t1 + (m->t2 - m->t1) * k;
}
static RS_CODE void rs_bump(const rs_mat_t *m, const float *p, float *n) {
    const float k = 1.0f / m->bscale;
    if (m->ripples) {                           // rings on the water around the middle
        const float r = sqrtf(p[0] * p[0] + p[2] * p[2]), w = r > 1e-4f ? m->bump * 0.3f * sinf(r * k * (2.0f * RS_PI)) / r : 0;
        n[0] += p[0] * w; n[2] += p[2] * w;
    } else {
        float q[3] = { p[0] * k, p[1] * k, p[2] * k }; const float a = rs_noise(q);
        for (int i = 0; i < 3; i++) { q[i] += 0.1f; n[i] -= (rs_noise(q) - a) * 3.0f * m->bump; q[i] -= 0.1f; }
    }
    rtv_norm(n);
}
// how much of light l reaches p: 0-1 a colour (glass lets its own through)
static RS_CODE void rs_shadow(const float *p, const float *l, float dist, float *k) {
    k[0] = k[1] = k[2] = 1;
    const int no = rs_s->nobj;
    for (int i = 0; i < no; i++) {
        const float t = rs_meet(&rs_o[i], p, l, dist);
        if (t == 0) continue;
        const rs_mat_t *const m = &rs_s->mat[rs_o[i].mat];
        if (m->t1 <= 0 && m->t2 <= 0) { k[0] = k[1] = k[2] = 0; return; }
        const float at[3] = { p[0] + l[0] * t, p[1] + l[1] * t, p[2] + l[2] * t }; float c[3];
        const float tr = rs_pigment_at(m, at, c);
        for (int j = 0; j < 3; j++) k[j] *= tr * (0.3f + 0.7f * c[j]);
    }
}
static float rs_power(float a, float n) { return a > 0 ? rs_exp(n * rs_log(a)) : 0; }
// the ray's colour, added to acc
static RS_CODE void rs_ray(float *o, float *d, float *acc) {
    const rs_t *const s = rs_s; const int no = s->nobj;
    float w[3] = { 1, 1, 1 }, ko[3], kd[3], kw[3]; int depth = 0, kept = -1;     // (kept: what glass mirrors, for afterwards)
    bool last = false;
    for (;;) {
        float t = 1e6f; int hit = -1;
        for (int i = 0; i < no; i++) { const float x = rs_meet(&rs_o[i], o, d, t); if (x != 0) { t = x; hit = i; } }
        if (s->fog > 0) {
            const float k = rs_exp(-t / s->fog);
            for (int i = 0; i < 3; i++) { acc[i] += w[i] * s->fogc[i] * (1.0f - k); w[i] *= k; }
        }
        bool on = false;
        if (hit < 0) {
            const float k = d[1] > 0 ? d[1] : 0;
            for (int i = 0; i < 3; i++) acc[i] += w[i] * (s->sky1[i] + (s->sky2[i] - s->sky1[i]) * k);
        } else {
            const rs_mat_t *const m = &s->mat[rs_o[hit].mat];
            float p[3], n[3], c[3], lit[3], shine[3] = { 0, 0, 0 };
            for (int i = 0; i < 3; i++) p[i] = o[i] + d[i] * t;
            rs_facing(&rs_o[hit], p, n);
            float dn = rtv_dot(n, d);
            const bool inside = dn > 0;
            if (inside) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; dn = -dn; }
            if (m->bump != 0) { rs_bump(m, p, n); dn = rtv_dot(n, d); if (dn > -0.01f) dn = -0.01f; }
            const float tr = rs_pigment_at(m, p, c), back = 1.0f - tr;
            const float r[3] = { d[0] - 2 * dn * n[0], d[1] - 2 * dn * n[1], d[2] - 2 * dn * n[2] };
            lit[0] = lit[1] = lit[2] = m->amb;
            if (!inside || tr <= 0) for (int j = 0; j < s->nlight; j++) {
                const rs_light_t *const L = &s->light[j]; float l[3], k[3];
                for (int i = 0; i < 3; i++) l[i] = L->p[i] - p[i] + (L->soft > 0 ? rt_rf() * L->soft : 0);
                const float dist = sqrtf(rtv_dot(l, l)); if (dist < 1e-6f) continue;
                for (int i = 0; i < 3; i++) l[i] /= dist;
                const float lam = rtv_dot(l, n);
                if (lam <= 0) continue;
                if (L->dark) k[0] = k[1] = k[2] = 1; else { rs_shadow(p, l, dist, k); if (k[0] + k[1] + k[2] <= 0) continue; }
                const float sp = m->phong > 0 ? m->phong * rs_power(rtv_dot(l, r), m->psize) : 0;
                for (int i = 0; i < 3; i++) { lit[i] += m->dif * lam * L->c[i] * k[i]; shine[i] += sp * L->c[i] * k[i]; }
            }
            for (int i = 0; i < 3; i++) acc[i] += w[i] * (c[i] * lit[i] * back + shine[i]);
            if (++depth < s->depth) {
                float rf = m->refl;
                if (tr > 0) {                   // on through it, bent; what it mirrors waits
                    const float e = inside ? m->ior : 1.0f / m->ior, z = 1.0f - e * e * (1.0f - dn * dn);
                    if (m->ior != 1.0f) { float g = (m->ior - 1) / (m->ior + 1); g *= g; float x = 1.0f + dn; const float x2 = x * x; x = x2 * x2 * x; rf += (1.0f - rf) * (g + (1.0f - g) * x); }
                    if (z <= 0) { for (int i = 0; i < 3; i++) { w[i] *= tr; d[i] = r[i]; } }
                    else {
                        if (rf > 0.02f && kept < 0 && !inside) { kept = depth; for (int i = 0; i < 3; i++) { ko[i] = p[i]; kd[i] = r[i]; kw[i] = w[i] * rf; } }
                        const float q = -e * dn - sqrtf(z), g = tr * (1.0f - (inside ? 0 : rf));
                        for (int i = 0; i < 3; i++) { w[i] *= inside ? g : g * (0.15f + 0.85f * c[i]); d[i] = e * d[i] + q * n[i]; }
                        rtv_norm(d);
                    }
                    on = true;
                } else if (rf > 0) { for (int i = 0; i < 3; i++) { w[i] *= rf; d[i] = r[i]; } on = true; }
                for (int i = 0; i < 3; i++) o[i] = p[i];
                if (w[0] + w[1] + w[2] < 0.03f) on = false;
            }
        }
        if (on) continue;
        if (kept < 0 || last) return;
        for (int i = 0; i < 3; i++) { o[i] = ko[i]; d[i] = kd[i]; w[i] = kw[i]; }
        depth = kept; last = true;              // (once a ray)
    }
}
// before a picture: the camera, the objects brought into SRAM
static RS_CODE void rs_begin(int w, int h, bool sram) {
    rs_t *const s = RS; rs_o = s->obj;
    if (sram) { memcpy(zc_buf, s->obj, s->nobj * sizeof(rs_obj_t)); rs_o = (const rs_obj_t *)(const void *)zc_buf; }
    float a[3];
    for (int i = 0; i < 3; i++) a[i] = s->loc[i] - s->look[i];
    if (rs_on & 2) {                            // RT_VIEW: around what it looks at
        const float up = s->pitch * (RS_PI / 180.0f), l = sqrtf(rtv_dot(a, a)), g = sqrtf(a[0] * a[0] + a[2] * a[2]);
        float el = atan2f(a[1], g) + up, az = atan2f(a[0], a[2]) + s->yaw * (RS_PI / 180.0f);
        el = el > 1.55f ? 1.55f : el < -1.55f ? -1.55f : el;
        const float z = s->zoom > 0 ? l / s->zoom : l;
        a[0] = z * cosf(el) * sinf(az); a[1] = z * sinf(el); a[2] = z * cosf(el) * cosf(az);
    } else s->depth = 5;
    for (int i = 0; i < 3; i++) { s->eye[i] = s->look[i] + a[i]; s->fwd[i] = -a[i]; }
    if (rtv_dot(a, a) < 1e-9f) s->fwd[2] = 1;
    rtv_norm(s->fwd);
    float up[3] = { 0, 1, 0 };
    if (fabsf(s->fwd[1]) > 0.9999f) { up[1] = 0; up[2] = 1; }
    rtv_cross(s->right, up, s->fwd); rtv_norm(s->right);
    rtv_cross(s->up, s->fwd, s->right);
    s->xs = rt_xs; s->ox = s->oy = 0;
    if (rs_on & 4) {                            // RT_PART
        s->ox = (float)(w / 2 + s->part[2] - s->part[0] / 2); s->oy = (float)(s->part[1] / 2 - s->part[3] - h / 2);
        w = s->part[0]; h = s->part[1];
    }
    s->pix = s->tanh > 0 ? s->tanh / ((float)w * 0.5f * rt_xs) : 1.0f / (float)h;
    rs_s = (const rs_t *)(const void *)hal_card_cached(RS_MEM, offsetof(rs_t, text));
    if (!sram) rs_o = rs_s->obj;
}
static RS_CODE void rs_dot(float x, float y, int rays, float *acc) {
    const rs_t *const s = rs_s;
    for (int p = 0; p < rays; p++) {            // (spread evenly over the dot)
        float u = 0, v = 0;
        if (rays > 1) { u = 0.7548777f * (float)p + 0.25f; v = 0.5698403f * (float)p + 0.25f; u -= floorf(u) + 0.5f; v -= floorf(v) + 0.5f; }
        const float a = (x + s->ox + u) * s->xs * s->pix, b = (y + s->oy + v) * s->pix;
        float o[3], d[3];
        for (int i = 0; i < 3; i++) { o[i] = s->eye[i]; d[i] = s->fwd[i] + s->right[i] * a + s->up[i] * b; }
        rtv_norm(d);
        rs_ray(o, d, acc);
    }
}

// ---------------------------------------------------------------- for an editor: RT_PICK, RT_WIRE
typedef struct { int view, x, y, w, h; float cu, cv, k; } rs_view_t;     // k: dots a unit across
static const uint8_t rs_axes[4][3] = { { 0, 0, 0 }, { 0, 2, 1 }, { 0, 1, 2 }, { 2, 1, 0 } };   // a view's u, v and what it looks along
static RS_CODE void rs_view(const rs_view_t *v) { rs_on &= (uint8_t)~4; rt_xs = rs_on & 2 ? 1.0f / RS->aspect : 1.0f; rs_begin(v->w > 0 ? v->w : 1, v->h > 0 ? v->h : 1, false); }
static RS_CODE int16_t rs_cm(float v) { v = v * 100.0f + (v < 0 ? -0.5f : 0.5f); return (int16_t)(v > 32767.0f ? 32767.0f : v < -32767.0f ? -32767.0f : v); }
// a place -> its dot (from the middle of the view); false: behind the eye
static RS_CODE bool rs_spot(const rs_view_t *v, const float *p, float *x, float *y) {
    const rs_t *const s = rs_s;
    if (v->view) { const uint8_t *const a = rs_axes[v->view & 3]; *x = (p[a[0]] - v->cu) * v->k; *y = (p[a[1]] - v->cv) * v->k * s->xs; return true; }
    const float q[3] = { p[0] - s->eye[0], p[1] - s->eye[1], p[2] - s->eye[2] }; const float z = rtv_dot(q, s->fwd);
    if (z < 0.05f) return false;
    *x = rtv_dot(q, s->right) / (z * s->pix * s->xs); *y = rtv_dot(q, s->up) / (z * s->pix);
    return true;
}
static RS_CODE int rs_pick(const rs_view_t *v, int dx, int dy, float plane, int16_t *r) {
    rs_view(v);
    const rs_t *const s = rs_s; float o[3], d[3], at[3] = { 0, 0, 0 }, on[3] = { 0, 0, 0 }; int hit = 255;
    const float x = (float)(dx - v->w / 2), y = (float)(v->h / 2 - dy);
    if (v->view) {
        const uint8_t *const a = rs_axes[v->view & 3]; const float k = v->k > 0 ? v->k : 1;
        o[a[0]] = v->cu + x / k; o[a[1]] = v->cv + y / (k * s->xs); o[a[2]] = (v->view & 3) == 2 ? -200.0f : 200.0f;
        d[a[0]] = d[a[1]] = 0; d[a[2]] = (v->view & 3) == 2 ? 1.0f : -1.0f;
        on[0] = o[0]; on[1] = o[1]; on[2] = o[2]; on[a[2]] = plane;
    } else {
        for (int i = 0; i < 3; i++) { o[i] = s->eye[i]; d[i] = s->fwd[i] + s->right[i] * x * s->xs * s->pix + s->up[i] * y * s->pix; }
        rtv_norm(d);
        float t = fabsf(d[1]) > 1e-4f ? (plane - o[1]) / d[1] : -1;
        if (t <= 0 || t > 300.0f) t = 300.0f;   // (over the horizon: far away)
        for (int i = 0; i < 3; i++) on[i] = o[i] + d[i] * t;
    }
    float t = 1e6f, best = 26.0f;
    for (int i = 0; i < s->nobj; i++) { const float n = rs_meet(&rs_o[i], o, d, t); if (n != 0) { t = n; hit = i; } }
    if (hit < 255) for (int i = 0; i < 3; i++) at[i] = o[i] + d[i] * t;
    for (int i = 0; i < s->nlight; i++) {       // (a light: near its mark)
        float lx, ly;
        if (!rs_spot(v, s->light[i].p, &lx, &ly)) continue;
        lx -= x; ly -= y; const float n = lx * lx + ly * ly;
        if (n < best) { best = n; hit = 128 + i; for (int j = 0; j < 3; j++) at[j] = s->light[i].p[j]; }
    }
    for (int i = 0; i < 3; i++) { r[i] = rs_cm(at[i]); r[3 + i] = rs_cm(on[i]); }
    return hit;
}
static RS_CODE void rs_edge(const rs_view_t *v, const float *a, const float *b, uint16_t c) {
    float x0, y0, x1, y1;
    if (!rs_spot(v, a, &x0, &y0) || !rs_spot(v, b, &x1, &y1)) return;
    if (fabsf(x0) > 4000 || fabsf(y0) > 4000 || fabsf(x1) > 4000 || fabsf(y1) > 4000) return;
    const int mx = v->x + v->w / 2, my = v->y + v->h / 2;
    line2d(mx + (int)floorf(x0 + 0.5f), my - (int)floorf(y0 + 0.5f), mx + (int)floorf(x1 + 0.5f), my - (int)floorf(y1 + 0.5f), c);
}
static RS_CODE void rs_hoop(const rs_view_t *v, const float *m, const float *a, float ra, const float *b, float rb, uint16_t c) {   // round m, by a and b
    float p[3], q[3];
    for (int k = 0; k <= 20; k++) {
        const float t = (float)k * (2.0f * RS_PI / 20.0f), x = cosf(t) * ra, y = sinf(t) * rb;
        for (int i = 0; i < 3; i++) q[i] = m[i] + a[i] * x + b[i] * y;
        if (k) rs_edge(v, p, q, c);
        p[0] = q[0]; p[1] = q[1]; p[2] = q[2];
    }
}
static RS_CODE void rs_across(const float *a, float *u, float *w) {  // two directions across a
    const float x[3] = { fabsf(a[0]) < 0.9f ? 1.0f : 0, fabsf(a[0]) < 0.9f ? 0 : 1.0f, 0 };
    rtv_cross(u, a, x); rtv_norm(u); rtv_cross(w, a, u);
}
static RS_CODE void rs_cage(const rs_view_t *v, const rs_obj_t *b, uint16_t c) {
    const float *const f = b->f; float u[3], w[3], p[3], q[3];
    const float ax[3] = { 1, 0, 0 }, ay[3] = { 0, 1, 0 }, az[3] = { 0, 0, 1 };
    switch (b->kind) {
    case RS_SPHERE:
        if (v->view) { const uint8_t *const a = rs_axes[v->view & 3]; const float *const e[3] = { ax, ay, az }; rs_hoop(v, f, e[a[0]], f[3], e[a[1]], f[3], c); break; }
        rs_hoop(v, f, ax, f[3], az, f[3], c); rs_hoop(v, f, rs_s->right, f[3], rs_s->up, f[3], c);
        break;
    case RS_BOX:
        rtv_cross(w, f + 6, f + 9);
        for (int k = 0; k < 12; k++) {          // along axis k / 4, at the four corners of the others
            const float *const a[3] = { f + 6, f + 9, w }; const int n = k / 4, m = (n + 1) % 3, l = (n + 2) % 3;
            for (int i = 0; i < 3; i++) {
                const float at = f[i] + a[m][i] * (k & 1 ? f[3 + m] : -f[3 + m]) + a[l][i] * (k & 2 ? f[3 + l] : -f[3 + l]);
                p[i] = at - a[n][i] * f[3 + n]; q[i] = at + a[n][i] * f[3 + n];
            }
            rs_edge(v, p, q, c);
        }
        break;
    case RS_CYL:
        rs_across(f + 3, u, w);
        for (int i = 0; i < 3; i++) q[i] = f[i] + f[3 + i] * f[6];
        if (f[7] > 0) rs_hoop(v, f, u, f[7], w, f[7], c);
        if (f[8] > 0) rs_hoop(v, q, u, f[8], w, f[8], c);
        for (int k = 0; k < 4; k++) {
            const float *const e = k & 1 ? w : u; const float g = k & 2 ? -1.0f : 1.0f; float r[3];
            for (int i = 0; i < 3; i++) { p[i] = f[i] + e[i] * g * f[7]; r[i] = q[i] + e[i] * g * f[8]; }
            rs_edge(v, p, r, c);
        }
        break;
    case RS_TORUS:
        rs_across(f + 3, u, w);
        rs_hoop(v, f, u, f[6] + f[7], w, f[6] + f[7], c); rs_hoop(v, f, u, f[6] - f[7], w, f[6] - f[7], c);
        for (int k = 0; k < 4; k++) {
            const float *const e = k & 1 ? w : u; const float g = k & 2 ? -f[6] : f[6];
            for (int i = 0; i < 3; i++) p[i] = f[i] + e[i] * g;
            rs_hoop(v, p, e, f[7], f + 3, f[7], c);
        }
        break;
    case RS_DISC: rs_across(f + 3, u, w); rs_hoop(v, f, u, f[6], w, f[6], c); break;
    case RS_TRI:
        for (int i = 0; i < 3; i++) { p[i] = f[i] + f[3 + i]; q[i] = f[i] + f[6 + i]; }
        rs_edge(v, f, p, c); rs_edge(v, p, q, c); rs_edge(v, q, f, c);
        break;
    }
}
static RS_CODE void rs_wire(const rs_view_t *v, int flags, int picked, uint16_t c, uint16_t cp, uint16_t cg) {
    rs_view(v);
    const rs_t *const s = rs_s; const uint8_t *const a = rs_axes[v->view & 3];
    if ((flags & 1) && v->view && v->k >= 3.0f) {
        const float eu = (float)v->w / 2 / v->k, ev = (float)v->h / 2 / (v->k * s->xs); float p[3] = { 0 }, q[3] = { 0 };
        for (float x = floorf(v->cu - eu); x <= v->cu + eu; x += 1) { p[a[0]] = q[a[0]] = x; p[a[1]] = v->cv - ev - 1; q[a[1]] = v->cv + ev + 1; rs_edge(v, p, q, cg); }
        for (float y = floorf(v->cv - ev); y <= v->cv + ev; y += 1) { p[a[1]] = q[a[1]] = y; p[a[0]] = v->cu - eu - 1; q[a[0]] = v->cu + eu + 1; rs_edge(v, p, q, cg); }
    }
    if (!(flags & 2)) for (int i = 0; i < s->nobj; i++) if (i != picked) rs_cage(v, &rs_o[i], c);
    if (picked < s->nobj) rs_cage(v, &rs_o[picked], cp);
    for (int i = 0; i < s->nlight; i++) {       // a light: a star
        const bool me = picked == 128 + i; float x, y;
        if (!me && !(flags & 4)) continue;
        if (!rs_spot(v, s->light[i].p, &x, &y) || fabsf(x) > 2000 || fabsf(y) > 2000) continue;
        const int px = v->x + v->w / 2 + (int)x, py = v->y + v->h / 2 - (int)y; const uint16_t k = me ? cp : c;
        line2d(px - 4, py, px + 4, py, k); line2d(px, py - 3, px, py + 3, k); line2d(px - 3, py - 2, px + 3, py + 2, k); line2d(px - 3, py + 2, px + 3, py - 2, k);
    }
    if ((flags & 4) && v->view) {               // the camera: what its picture takes in
        float p[2][3];
        for (int k = 0; k < 2; k++) for (int i = 0; i < 3; i++) p[k][i] = s->eye[i] + s->fwd[i] * 1.5f + s->right[i] * (k ? 0.6f : -0.6f);
        rs_edge(v, s->eye, p[0], cp); rs_edge(v, s->eye, p[1], cp); rs_edge(v, p[0], p[1], cp);
    }
}
