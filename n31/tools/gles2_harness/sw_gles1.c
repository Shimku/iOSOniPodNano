/* Software OpenGL ES 1.1 stand-in for MBXGLEngine_hw (test harness only).
 * Included by harness.c after n31_gles2_mbx.c so it can use the SLOT_* list.
 * Supports what the shim emits: matrices, vertex/color/texcoord arrays
 * (client memory or VBOs), two texture units with MODULATE / REPLACE / ADD /
 * DECAL / COMBINE, alpha blending, scissor, viewport, triangles, strips and
 * fans. Nearest-texel sampling; no depth buffer. */
#include <math.h>
#include "sw_gles1.h"

#define SW_MAXTEX 64
#define SW_MAXBUF 64

typedef struct { int size; uint32_t type; int stride; const void *ptr; uint32_t vbo; } SwArr;
typedef struct { int w, h; uint8_t *px; int wrap_s, wrap_t; } SwTex;
typedef struct {
    uint32_t mode;                       /* GL_TEXTURE_ENV_MODE */
    uint32_t crgb, calpha;               /* COMBINE functions */
    uint32_t src_rgb[3], src_a[3], op_rgb[3], op_a[3];
    float    env_color[4];
} SwEnv;

static struct {
    float fb[SW_H][SW_W][4];
    float clear[4];
    float mv[16], proj[16], texm[2][16];
    uint32_t mmode;
    uint32_t active, client;
    int tex2d[2], blend, scissor;
    int vtx_on, col_on, tc_on[2];
    SwArr vtx, col, tc[2];
    float color[4];
    uint32_t array_buf, elem_buf;
    struct { uint32_t id; uint8_t *data; intptr_t size; } bufs[SW_MAXBUF];
    SwTex tex[SW_MAXTEX];
    uint32_t bound[2];
    SwEnv env[2];
    uint32_t bsrc, bdst;
    int vp[4], sc[4];
    uint32_t next_id;
    int ctx_tag;
} S;

static void ident(float *m) { memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1; }
static void mulmv(const float *m, const float *v, float *o) {
    for (int r = 0; r < 4; r++)
        o[r] = m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + m[12 + r] * v[3];
}
static float *cur_mat(void) {
    if (S.mmode == GL_PROJECTION) return S.proj;
    if (S.mmode == GL_TEXTURE) return S.texm[S.active == GL_TEXTURE1];
    return S.mv;
}
static uint8_t *buf_data(uint32_t id) {
    for (int i = 0; i < SW_MAXBUF; i++) if (S.bufs[i].id == id) return S.bufs[i].data;
    return NULL;
}

/* ---- GLES 1.1 entry points (ctx first, like the real GLI dispatch) ---- */
static void sw_noop(void *c, ...) { (void)c; }
static int  sw_ret0(void *c, ...) { (void)c; return 0; }
static void sw_active_tex(void *c, uint32_t t) { (void)c; S.active = t; }
static void sw_client_tex(void *c, uint32_t t) { (void)c; S.client = t; }
static void sw_set_cap(uint32_t cap, int on) {
    if (cap == GL_TEXTURE_2D) S.tex2d[S.active == GL_TEXTURE1] = on;
    else if (cap == 0x0BE2) S.blend = on;          /* GL_BLEND */
    else if (cap == 0x0C11) S.scissor = on;        /* GL_SCISSOR_TEST */
}
static void sw_enable(void *c, uint32_t cap) { (void)c; sw_set_cap(cap, 1); }
static void sw_disable(void *c, uint32_t cap) { (void)c; sw_set_cap(cap, 0); }
static void sw_set_cs(uint32_t a, int on) {
    if (a == GL_VERTEX_ARRAY) S.vtx_on = on;
    else if (a == GL_COLOR_ARRAY) S.col_on = on;
    else if (a == GL_TEXTURE_COORD_ARRAY) S.tc_on[S.client == GL_TEXTURE1] = on;
}
static void sw_enable_cs(void *c, uint32_t a) { (void)c; sw_set_cs(a, 1); }
static void sw_disable_cs(void *c, uint32_t a) { (void)c; sw_set_cs(a, 0); }
static void sw_matrix_mode(void *c, uint32_t m) { (void)c; S.mmode = m; }
static void sw_load_matrixf(void *c, const float *m) { (void)c; memcpy(cur_mat(), m, 64); }
static void sw_load_identity(void *c) { (void)c; ident(cur_mat()); }
static void sw_set_arr(SwArr *a, int size, uint32_t type, int stride, const void *ptr) {
    a->size = size; a->type = type; a->stride = stride; a->ptr = ptr; a->vbo = S.array_buf;
}
static void sw_vertex_ptr(void *c, int s, uint32_t t, int st, const void *p) { (void)c; sw_set_arr(&S.vtx, s, t, st, p); }
static void sw_color_ptr(void *c, int s, uint32_t t, int st, const void *p) { (void)c; sw_set_arr(&S.col, s, t, st, p); }
static void sw_texcoord_ptr(void *c, int s, uint32_t t, int st, const void *p) { (void)c; sw_set_arr(&S.tc[S.client == GL_TEXTURE1], s, t, st, p); }
static void sw_color4f(void *c, float r, float g, float b, float a) { (void)c; S.color[0] = r; S.color[1] = g; S.color[2] = b; S.color[3] = a; }
static void sw_texenvi(void *c, uint32_t target, uint32_t pname, int v) {
    (void)c; (void)target;
    SwEnv *e = &S.env[S.active == GL_TEXTURE1];
    switch (pname) {
    case GL_TEXTURE_ENV_MODE: e->mode = (uint32_t)v; break;
    case GL_COMBINE_RGB: e->crgb = (uint32_t)v; break;
    case GL_COMBINE_ALPHA: e->calpha = (uint32_t)v; break;
    case GL_SRC0_RGB: case GL_SRC1_RGB: case GL_SRC2_RGB: e->src_rgb[pname - GL_SRC0_RGB] = (uint32_t)v; break;
    case GL_SRC0_ALPHA: case GL_SRC1_ALPHA: case GL_SRC2_ALPHA: e->src_a[pname - GL_SRC0_ALPHA] = (uint32_t)v; break;
    case GL_OPERAND0_RGB: case GL_OPERAND1_RGB: case GL_OPERAND2_RGB: e->op_rgb[pname - GL_OPERAND0_RGB] = (uint32_t)v; break;
    case GL_OPERAND0_ALPHA: case GL_OPERAND1_ALPHA: case GL_OPERAND2_ALPHA: e->op_a[pname - GL_OPERAND0_ALPHA] = (uint32_t)v; break;
    default: break;
    }
}
static void sw_texenvfv(void *c, uint32_t target, uint32_t pname, const float *v) {
    (void)c; (void)target;
    if (pname == GL_TEXTURE_ENV_COLOR) memcpy(S.env[S.active == GL_TEXTURE1].env_color, v, 16);
    else if (pname == GL_TEXTURE_ENV_MODE || (pname >= GL_COMBINE_RGB && pname <= GL_OPERAND2_ALPHA))
        sw_texenvi(c, target, pname, (int)v[0]);
}
static void sw_texenvf(void *c, uint32_t target, uint32_t pname, float v) { sw_texenvi(c, target, pname, (int)v); }
static void sw_blend_func(void *c, uint32_t s, uint32_t d) { (void)c; S.bsrc = s; S.bdst = d; }
static void sw_viewport(void *c, int x, int y, int w, int h) { (void)c; S.vp[0] = x; S.vp[1] = y; S.vp[2] = w; S.vp[3] = h; }
static void sw_scissor(void *c, int x, int y, int w, int h) { (void)c; S.sc[0] = x; S.sc[1] = y; S.sc[2] = w; S.sc[3] = h; }
static void sw_clear(void *c, uint32_t mask) {
    (void)c;
    if (!(mask & GL_COLOR_BUFFER_BIT)) return;
    for (int y = 0; y < SW_H; y++)
        for (int x = 0; x < SW_W; x++) {
            if (S.scissor && (x < S.sc[0] || y < S.sc[1] || x >= S.sc[0] + S.sc[2] || y >= S.sc[1] + S.sc[3])) continue;
            memcpy(S.fb[y][x], S.clear, 16);
        }
}
static void sw_bind_buf(void *c, uint32_t target, uint32_t id) {
    (void)c;
    if (target == 0x8892) S.array_buf = id; else S.elem_buf = id;
}
static void sw_buffer_data(void *c, uint32_t target, intptr_t size, const void *data, uint32_t usage) {
    (void)c; (void)usage;
    uint32_t id = (target == 0x8892) ? S.array_buf : S.elem_buf;
    int slot = -1;
    for (int i = 0; i < SW_MAXBUF; i++) if (S.bufs[i].id == id) slot = i;
    for (int i = 0; slot < 0 && i < SW_MAXBUF; i++) if (!S.bufs[i].id) slot = i;
    if (slot < 0 || !id) return;
    free(S.bufs[slot].data);
    S.bufs[slot].id = id;
    S.bufs[slot].size = size;
    S.bufs[slot].data = calloc(1, (size_t)size + 1);
    if (data) memcpy(S.bufs[slot].data, data, (size_t)size);
}
static void sw_buffer_sub_data(void *c, uint32_t target, intptr_t off, intptr_t size, const void *data) {
    (void)c;
    uint8_t *d = buf_data(target == 0x8892 ? S.array_buf : S.elem_buf);
    if (d && data) memcpy(d + off, data, (size_t)size);
}
static uint8_t sw_unmap(void *c, uint32_t t) { (void)c; (void)t; return 1; }
static SwTex *sw_tex_for(uint32_t id) { return (id && id < SW_MAXTEX) ? &S.tex[id] : NULL; }
static void sw_bind_tex(void *c, uint32_t target, uint32_t id) { (void)c; (void)target; S.bound[S.active == GL_TEXTURE1] = id; }
static void sw_tex_parami(void *c, uint32_t target, uint32_t pname, int v) {
    (void)c; (void)target;
    SwTex *t = sw_tex_for(S.bound[S.active == GL_TEXTURE1]);
    if (!t) return;
    if (pname == 0x2802) t->wrap_s = v;
    if (pname == 0x2803) t->wrap_t = v;
}
static void sw_tex_paramf(void *c, uint32_t target, uint32_t pname, float v) { sw_tex_parami(c, target, pname, (int)v); }
static void sw_tex_paramiv(void *c, uint32_t target, uint32_t pname, const int *v) { sw_tex_parami(c, target, pname, v[0]); }
static void sw_tex_paramfv(void *c, uint32_t target, uint32_t pname, const float *v) { sw_tex_parami(c, target, pname, (int)v[0]); }
static void sw_tex_image(void *c, uint32_t target, int level, int ifmt, int w, int h, int border,
                         uint32_t fmt, uint32_t type, const void *px) {
    (void)c; (void)target; (void)ifmt; (void)border; (void)type;
    SwTex *t = sw_tex_for(S.bound[S.active == GL_TEXTURE1]);
    if (!t || level != 0) return;
    free(t->px);
    t->w = w; t->h = h;
    t->px = calloc((size_t)w * h, 4);
    if (!px) return;
    const uint8_t *s = px;
    for (int i = 0; i < w * h; i++) {
        uint8_t *o = t->px + i * 4;
        if (fmt == 0x1908) { memcpy(o, s + i * 4, 4); }                                  /* RGBA */
        else if (fmt == 0x1907) { memcpy(o, s + i * 3, 3); o[3] = 255; }                 /* RGB */
        else if (fmt == 0x1906) { o[0] = o[1] = o[2] = 0; o[3] = s[i]; }                 /* ALPHA */
        else if (fmt == 0x1909) { o[0] = o[1] = o[2] = s[i]; o[3] = 255; }               /* LUMINANCE */
        else if (fmt == 0x80E1) { o[0] = s[i * 4 + 2]; o[1] = s[i * 4 + 1]; o[2] = s[i * 4]; o[3] = s[i * 4 + 3]; } /* BGRA */
        else memcpy(o, s + i * 4, 4);
    }
}
static void sw_tex_sub_image(void *c, uint32_t target, int level, int xo, int yo, int w, int h,
                             uint32_t fmt, uint32_t type, const void *px) {
    (void)c; (void)target; (void)type; (void)fmt;
    SwTex *t = sw_tex_for(S.bound[S.active == GL_TEXTURE1]);
    if (!t || !t->px || level != 0 || !px) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (xo + x < t->w && yo + y < t->h)
                memcpy(t->px + ((yo + y) * t->w + xo + x) * 4, (const uint8_t *)px + (y * w + x) * 4, 4);
}
static void sw_get_intv(void *c, uint32_t pname, int *v) {
    (void)c;
    if (!v) return;
    if (pname == 0x0D33) *v = 1024;      /* MAX_TEXTURE_SIZE */
    else if (pname == 0x84E2) *v = 2;    /* MAX_TEXTURE_UNITS */
    else *v = 0;
}
static const uint8_t *sw_get_string(void *c, uint32_t n) {
    (void)c;
    if (n == GL_VENDOR) return (const uint8_t *)"harness";
    if (n == GL_RENDERER) return (const uint8_t *)"sw_gles1";
    if (n == GL_VERSION) return (const uint8_t *)"OpenGL ES-CM 1.1";
    return (const uint8_t *)"";
}

/* ---- vertex fetch and rasterization ---- */
static int fetch(const SwArr *a, int idx, float *out, int n) {
    const uint8_t *base;
    if (a->vbo) {
        base = buf_data(a->vbo);
        if (!base) return 0;
        base += (uintptr_t)a->ptr;
    } else {
        base = a->ptr;
        if (!base) return 0;
    }
    int esz = (a->type == 0x1406 || a->type == 0x140C) ? 4 : (a->type == 0x1402 || a->type == 0x1403) ? 2 : 1;
    int stride = a->stride ? a->stride : esz * a->size;
    const uint8_t *p = base + (size_t)idx * stride;
    for (int i = 0; i < n; i++) {
        float v = (i == 3) ? 1.0f : 0.0f;
        if (i < a->size) {
            switch (a->type) {
            case 0x1406: v = ((const float *)p)[i]; break;
            case 0x140C: v = ((const int32_t *)p)[i] / 65536.0f; break;
            case 0x1402: v = ((const int16_t *)p)[i]; break;
            case 0x1400: v = ((const int8_t *)p)[i]; break;
            case 0x1401: v = ((const uint8_t *)p)[i] / 255.0f; break;   /* colors */
            default: v = 0; break;
            }
        }
        out[i] = v;
    }
    return 1;
}
typedef struct { float x, y, w; float col[4]; float tc[2][2]; } SwV;
static int build_vertex(int idx, SwV *o) {
    float v[4], e[4], cl[4];
    if (!S.vtx_on || !fetch(&S.vtx, idx, v, 4)) return 0;
    mulmv(S.mv, v, e);
    mulmv(S.proj, e, cl);
    if (cl[3] == 0) cl[3] = 1e-6f;
    float nx = cl[0] / cl[3], ny = cl[1] / cl[3];
    o->x = S.vp[0] + (nx + 1) * 0.5f * S.vp[2];
    o->y = S.vp[1] + (ny + 1) * 0.5f * S.vp[3];
    o->w = cl[3];
    if (S.col_on && fetch(&S.col, idx, o->col, 4)) {
        if (S.col.type == 0x1401) { /* already normalized */ }
    } else memcpy(o->col, S.color, 16);
    for (int u = 0; u < 2; u++) {
        float t[4] = { 0, 0, 0, 1 }, tt[4];
        if (S.tc_on[u]) fetch(&S.tc[u], idx, t, 4);
        mulmv(S.texm[u], t, tt);
        o->tc[u][0] = tt[0] / (tt[3] ? tt[3] : 1);
        o->tc[u][1] = tt[1] / (tt[3] ? tt[3] : 1);
    }
    return 1;
}
static void sample(int unit, float s, float t, float *o) {
    SwTex *tx = sw_tex_for(S.bound[unit]);
    if (!tx || !tx->px || tx->w <= 0) { o[0] = o[1] = o[2] = o[3] = 1; return; }
    float fs = s * tx->w, ft = t * tx->h;
    int x = (int)floorf(fs), y = (int)floorf(ft);
    if (tx->wrap_s == 0x812F) x = x < 0 ? 0 : (x >= tx->w ? tx->w - 1 : x);
    else x = ((x % tx->w) + tx->w) % tx->w;
    if (tx->wrap_t == 0x812F) y = y < 0 ? 0 : (y >= tx->h ? tx->h - 1 : y);
    else y = ((y % tx->h) + tx->h) % tx->h;
    const uint8_t *p = tx->px + (y * tx->w + x) * 4;
    for (int i = 0; i < 4; i++) o[i] = p[i] / 255.0f;
}
static float comb_src(const SwEnv *e, uint32_t src, uint32_t op, int ch, const float *tex,
                      const float *prev, const float *prim) {
    const float *s = (src == GL_TEXTURE || src == GL_TEXTURE0 || src == GL_TEXTURE1) ? tex :
                     (src == GL_CONSTANT) ? e->env_color : (src == GL_PRIMARY_COLOR) ? prim : prev;
    switch (op) {
    case GL_SRC_COLOR: return s[ch];
    case GL_ONE_MINUS_SRC_COLOR: return 1 - s[ch];
    case GL_SRC_ALPHA: return s[3];
    case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    default: return s[ch];
    }
}
static float comb_fn(uint32_t fn, float a, float b, float c) {
    switch (fn) {
    case GL_REPLACE: return a;
    case GL_MODULATE: return a * b;
    case GL_ADD: return a + b;
    case 0x8574: return a + b - 0.5f;                   /* ADD_SIGNED */
    case GL_INTERPOLATE: return a * c + b * (1 - c);
    case GL_SUBTRACT: return a - b;
    default: return a * b;
    }
}
static void tex_stage(int u, const float *tc, const float *prim, float *col) {
    float t[4], prev[4];
    SwEnv *e = &S.env[u];
    memcpy(prev, col, 16);
    sample(u, tc[0], tc[1], t);
    switch (e->mode) {
    case GL_REPLACE: memcpy(col, t, 16); break;
    case GL_ADD: for (int i = 0; i < 3; i++) col[i] = prev[i] + t[i]; col[3] = prev[3] * t[3]; break;
    case 0x2101: for (int i = 0; i < 3; i++) col[i] = prev[i] * (1 - t[3]) + t[i] * t[3]; break; /* DECAL */
    case GL_COMBINE:
        for (int ch = 0; ch < 4; ch++) {
            const uint32_t *src = ch < 3 ? e->src_rgb : e->src_a;
            const uint32_t *op = ch < 3 ? e->op_rgb : e->op_a;
            uint32_t fn = ch < 3 ? e->crgb : e->calpha;
            float a = comb_src(e, src[0], op[0], ch, t, prev, prim);
            float b = comb_src(e, src[1], op[1], ch, t, prev, prim);
            float c = comb_src(e, src[2], op[2], ch, t, prev, prim);
            col[ch] = comb_fn(fn, a, b, c);
        }
        break;
    default: for (int i = 0; i < 4; i++) col[i] = prev[i] * t[i]; break; /* MODULATE */
    }
    for (int i = 0; i < 4; i++) col[i] = col[i] < 0 ? 0 : (col[i] > 1 ? 1 : col[i]);
}
static float bfac(uint32_t f, const float *s, const float *d, int ch) {
    switch (f) {
    case GL_ZERO: return 0;
    case GL_ONE: return 1;
    case GL_SRC_ALPHA: return s[3];
    case GL_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case 0x0304: return d[3];
    case 0x0305: return 1 - d[3];
    case GL_SRC_COLOR: return s[ch];
    case GL_ONE_MINUS_SRC_COLOR: return 1 - s[ch];
    case 0x0306: return d[ch];
    case 0x0307: return 1 - d[ch];
    default: return 1;
    }
}
static void raster_tri(const SwV *a, const SwV *b, const SwV *c) {
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (fabsf(area) < 1e-6f) return;
    int x0 = (int)floorf(fminf(a->x, fminf(b->x, c->x))), x1 = (int)ceilf(fmaxf(a->x, fmaxf(b->x, c->x)));
    int y0 = (int)floorf(fminf(a->y, fminf(b->y, c->y))), y1 = (int)ceilf(fmaxf(a->y, fmaxf(b->y, c->y)));
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > SW_W) x1 = SW_W; if (y1 > SW_H) y1 = SW_H;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            if (S.scissor && (x < S.sc[0] || y < S.sc[1] || x >= S.sc[0] + S.sc[2] || y >= S.sc[1] + S.sc[3])) continue;
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b->x - px) * (c->y - py) - (c->x - px) * (b->y - py)) / area;
            float w1 = ((c->x - px) * (a->y - py) - (a->x - px) * (c->y - py)) / area;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float prim[4], col[4];
            for (int i = 0; i < 4; i++) prim[i] = a->col[i] * w0 + b->col[i] * w1 + c->col[i] * w2;
            memcpy(col, prim, 16);
            for (int u = 0; u < 2; u++) {
                if (!S.tex2d[u]) continue;
                float tc[2] = { a->tc[u][0] * w0 + b->tc[u][0] * w1 + c->tc[u][0] * w2,
                                a->tc[u][1] * w0 + b->tc[u][1] * w1 + c->tc[u][1] * w2 };
                tex_stage(u, tc, prim, col);
            }
            float *d = S.fb[y][x];
            if (S.blend) {
                float o[4];
                for (int ch = 0; ch < 4; ch++)
                    o[ch] = col[ch] * bfac(S.bsrc, col, d, ch) + d[ch] * bfac(S.bdst, col, d, ch);
                for (int ch = 0; ch < 4; ch++) d[ch] = o[ch] > 1 ? 1 : (o[ch] < 0 ? 0 : o[ch]);
            } else memcpy(d, col, 16);
        }
}
static void draw_idx(uint32_t mode, int count, int (*idx)(int, const void *), const void *ctx) {
    SwV v[3];
    if (mode == 4) {                                     /* TRIANGLES */
        for (int i = 0; i + 2 < count; i += 3)
            if (build_vertex(idx(i, ctx), &v[0]) && build_vertex(idx(i + 1, ctx), &v[1]) &&
                build_vertex(idx(i + 2, ctx), &v[2])) raster_tri(&v[0], &v[1], &v[2]);
    } else if (mode == 5) {                              /* TRIANGLE_STRIP */
        for (int i = 0; i + 2 < count; i++)
            if (build_vertex(idx(i, ctx), &v[0]) && build_vertex(idx(i + 1, ctx), &v[1]) &&
                build_vertex(idx(i + 2, ctx), &v[2])) raster_tri(&v[0], &v[1], &v[2]);
    } else if (mode == 6) {                              /* TRIANGLE_FAN */
        for (int i = 1; i + 1 < count; i++)
            if (build_vertex(idx(0, ctx), &v[0]) && build_vertex(idx(i, ctx), &v[1]) &&
                build_vertex(idx(i + 1, ctx), &v[2])) raster_tri(&v[0], &v[1], &v[2]);
    }
}
static int idx_lin(int i, const void *c) { return *(const int *)c + i; }
typedef struct { const uint8_t *p; uint32_t type; } SwIdx;
static int idx_buf(int i, const void *c) {
    const SwIdx *x = c;
    return x->type == 0x1403 ? ((const uint16_t *)x->p)[i] : x->p[i];
}
static void sw_draw_arrays(void *c, uint32_t mode, int first, int count) { (void)c; draw_idx(mode, count, idx_lin, &first); }
static void sw_draw_elems(void *c, uint32_t mode, int count, uint32_t type, const void *ind) {
    (void)c;
    SwIdx x = { ind, type };
    if (S.elem_buf) { uint8_t *b = buf_data(S.elem_buf); if (!b) return; x.p = b + (uintptr_t)ind; }
    if (!x.p) return;
    draw_idx(mode, count, idx_buf, &x);
}

/* ---- harness API ---- */
void *sw_ctx(void) { return &S.ctx_tag; }
void sw_clear_color(float r, float g, float b, float a) { S.clear[0] = r; S.clear[1] = g; S.clear[2] = b; S.clear[3] = a; }
uint32_t sw_gen_id(void) { return ++S.next_id; }
void sw_install(void **d) {
    memset(&S, 0, sizeof(S));
    ident(S.mv); ident(S.proj); ident(S.texm[0]); ident(S.texm[1]);
    S.mmode = GL_MODELVIEW; S.active = S.client = GL_TEXTURE0;
    S.color[0] = S.color[1] = S.color[2] = S.color[3] = 1;
    S.env[0].mode = S.env[1].mode = GL_MODULATE;
    S.bsrc = GL_ONE; S.bdst = GL_ZERO;
    S.vp[2] = SW_W; S.vp[3] = SW_H;
    for (int i = 0; i < SW_SLOTS; i++) d[i] = (void *)sw_ret0;
    d[SLOT_ACTIVE_TEXTURE] = (void *)sw_active_tex;
    d[SLOT_CLIENT_ACTIVE_TEXTURE] = (void *)sw_client_tex;
    d[SLOT_ENABLE] = (void *)sw_enable;
    d[SLOT_DISABLE] = (void *)sw_disable;
    d[SLOT_ENABLE_CLIENT_STATE] = (void *)sw_enable_cs;
    d[SLOT_DISABLE_CLIENT_STATE] = (void *)sw_disable_cs;
    d[SLOT_MATRIX_MODE] = (void *)sw_matrix_mode;
    d[SLOT_LOAD_MATRIXF] = (void *)sw_load_matrixf;
    d[SLOT_LOAD_IDENTITY] = (void *)sw_load_identity;
    d[SLOT_VERTEX_POINTER] = (void *)sw_vertex_ptr;
    d[SLOT_TEXCOORD_POINTER] = (void *)sw_texcoord_ptr;
    d[SLOT_COLOR_POINTER] = (void *)sw_color_ptr;
    d[SLOT_COLOR4F] = (void *)sw_color4f;
    d[SLOT_TEXENVI] = (void *)sw_texenvi;
    d[SLOT_TEXENVF] = (void *)sw_texenvf;
    d[SLOT_TEXENVFV] = (void *)sw_texenvfv;
    d[SLOT_DRAW_ARRAYS] = (void *)sw_draw_arrays;
    d[SLOT_DRAW_ELEMENTS] = (void *)sw_draw_elems;
    d[SLOT_GET_STRING] = (void *)sw_get_string;
    d[SLOT_GET_INTEGERV] = (void *)sw_get_intv;
    d[SLOT_FINISH] = (void *)sw_noop;
    d[SLOT_FLUSH] = (void *)sw_noop;
    d[SLOT_CLEAR] = (void *)sw_clear;
    d[SLOT_SCISSOR] = (void *)sw_scissor;
    d[SLOT_VIEWPORT] = (void *)sw_viewport;
    d[SLOT_BIND_BUFFER] = (void *)sw_bind_buf;
    d[SLOT_BUFFER_DATA] = (void *)sw_buffer_data;
    d[SLOT_BUFFER_SUB_DATA] = (void *)sw_buffer_sub_data;
    d[SLOT_UNMAP_BUFFER_OES] = (void *)sw_unmap;
    d[SLOT_BLEND_FUNC] = (void *)sw_blend_func;
    d[SLOT_BIND_TEXTURE] = (void *)sw_bind_tex;
    d[SLOT_TEX_PARAMI] = (void *)sw_tex_parami;
    d[SLOT_TEX_PARAMF] = (void *)sw_tex_paramf;
    d[SLOT_TEX_PARAMIV] = (void *)sw_tex_paramiv;
    d[SLOT_TEX_PARAMFV] = (void *)sw_tex_paramfv;
    d[SLOT_TEX_IMAGE_2D] = (void *)sw_tex_image;
    d[SLOT_TEX_SUB_IMAGE_2D] = (void *)sw_tex_sub_image;
    d[SLOT_DISCARD_FB_HW] = (void *)sw_noop;
}
int sw_write_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", SW_W, SW_H);
    for (int y = SW_H - 1; y >= 0; y--)            /* GL origin is bottom-left */
        for (int x = 0; x < SW_W; x++)
            for (int c = 0; c < 3; c++) fputc((int)(S.fb[y][x][c] * 255.0f + 0.5f), f);
    fclose(f);
    return 0;
}
