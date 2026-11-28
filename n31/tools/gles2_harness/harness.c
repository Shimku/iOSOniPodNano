/* Host test harness for n31_gles2_mbx.c.
 *
 * Builds the shim unchanged for a Linux host, puts a small software GLES 1.1
 * (sw_gles1.c) where MBXGLEngine_hw normally is, and drives the patched GLI
 * dispatch table the way an app's GLES 2.0 calls would. Each demo writes a
 * 240x432 picture, so a shim change can be checked before it goes on a
 * device or into an emulated iOS image.
 *
 *   ./harness OUTDIR      writes OUTDIR/<demo>.ppm
 *
 * The shaders below are written for this harness in the styles common in
 * App Store era 2D engines and Xcode samples; no third-party code is used. */
#include "../n31_gles2_mbx.c"
#include "sw_gles1.c"

static void **D;            /* the dispatch table an app would call through */
static void *C;             /* the context pointer passed to every entry */

#define GL(slot, T, ...) ((T)D[slot])(C, __VA_ARGS__)
#define GL0(slot, T) ((T)D[slot])(C)

/* inferred GLES2 slots; in the stock shim these still point at the GLES 1.1
 * engine (no-ops here), which is how an unsupported query behaves */
#define H_SLOT_GET_ACTIVE_UNIFORM 626
#define H_SLOT_GET_ACTIVE_ATTRIB  631

typedef uint32_t (*t_create_shader)(void *, uint32_t);
typedef void (*t_shader_source)(void *, uint32_t, int, const char *const *, const int *);
typedef void (*t_u32)(void *, uint32_t);
typedef uint32_t (*t_create_prog)(void *);
typedef void (*t_attach)(void *, uint32_t, uint32_t);
typedef void (*t_bind_attrib)(void *, uint32_t, uint32_t, const char *);
typedef int (*t_get_loc)(void *, uint32_t, const char *);
typedef void (*t_getiv)(void *, uint32_t, uint32_t, int *);
typedef void (*t_get_active)(void *, uint32_t, uint32_t, int, int *, int *, uint32_t *, char *);
typedef void (*t_umat4)(void *, int, int, uint8_t, const float *);
typedef void (*t_u1i)(void *, int, int);
typedef void (*t_u4f)(void *, int, float, float, float, float);
typedef void (*t_u1f)(void *, int, float);
typedef void (*t_vap)(void *, uint32_t, int, uint32_t, uint8_t, int, const void *);
typedef void (*t_draw_arrays)(void *, uint32_t, int, int);
typedef void (*t_draw_elems)(void *, uint32_t, int, uint32_t, const void *);
typedef void (*t_bind)(void *, uint32_t, uint32_t);
typedef void (*t_tex_image)(void *, uint32_t, int, int, int, int, int, uint32_t, uint32_t, const void *);
typedef void (*t_tex_parami)(void *, uint32_t, uint32_t, int);
typedef void (*t_buffer_data)(void *, uint32_t, intptr_t, const void *, uint32_t);
typedef void (*t_rect)(void *, int, int, int, int);
typedef void (*t_blend)(void *, uint32_t, uint32_t);

static uint32_t mk_shader(uint32_t type, const char *src) {
    uint32_t s = GL(SLOT_CREATE_SHADER, t_create_shader, type);
    GL(SLOT_SHADER_SOURCE, t_shader_source, s, 1, &src, NULL);
    GL(SLOT_COMPILE_SHADER, t_u32, s);
    return s;
}
static uint32_t mk_program(const char *vs, const char *fs, const char *const *bind) {
    uint32_t p = GL0(SLOT_CREATE_PROGRAM, t_create_prog);
    GL(SLOT_ATTACH_SHADER, t_attach, p, mk_shader(GL_VERTEX_SHADER, vs));
    GL(SLOT_ATTACH_SHADER, t_attach, p, mk_shader(GL_FRAGMENT_SHADER, fs));
    for (int i = 0; bind && bind[i]; i++)
        GL(SLOT_BIND_ATTRIB_LOC, t_bind_attrib, p, (uint32_t)i, bind[i]);
    GL(SLOT_LINK_PROGRAM, t_u32, p);
    return p;
}
static void ortho(float *m, float l, float r, float b, float t) {
    memset(m, 0, 64);
    m[0] = 2 / (r - l); m[5] = 2 / (t - b); m[10] = -1;
    m[12] = -(r + l) / (r - l); m[13] = -(t + b) / (t - b); m[15] = 1;
}
static void rot_trans(float *m, float deg, float tx, float ty, float s) {
    float a = deg * 3.14159265f / 180, c = cosf(a) * s, sn = sinf(a) * s;
    memset(m, 0, 64);
    m[0] = c; m[1] = sn; m[4] = -sn; m[5] = c; m[10] = 1; m[12] = tx; m[13] = ty; m[15] = 1;
}

/* procedural 64x64 RGBA textures */
static uint32_t mk_tex(int kind) {
    static uint8_t px[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            uint8_t *p = px + (y * 64 + x) * 4;
            if (kind == 0) {            /* sky gradient */
                p[0] = (uint8_t)(90 + y * 2); p[1] = (uint8_t)(150 + y); p[2] = 250; p[3] = 255;
            } else if (kind == 1) {     /* crate */
                int edge = x < 5 || y < 5 || x > 58 || y > 58 || abs(x - y) < 4 || abs(x + y - 63) < 4;
                p[0] = edge ? 120 : 200; p[1] = edge ? 70 : 140; p[2] = edge ? 30 : 70; p[3] = 255;
            } else if (kind == 2) {     /* soft round sun with alpha */
                float dx = x - 31.5f, dy = y - 31.5f, d = sqrtf(dx * dx + dy * dy);
                float a = d < 24 ? 1 : (d < 31 ? (31 - d) / 7 : 0);
                p[0] = 255; p[1] = 220; p[2] = 60; p[3] = (uint8_t)(a * 255);
            } else {                    /* white tile with a dark frame */
                int edge = x < 4 || y < 4 || x > 59 || y > 59;
                p[0] = p[1] = p[2] = edge ? 60 : 255; p[3] = 255;
            }
        }
    uint32_t id = sw_gen_id();
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, id);
    GL(SLOT_TEX_PARAMI, t_tex_parami, GL_TEXTURE_2D, 0x2802, 0x812F);
    GL(SLOT_TEX_PARAMI, t_tex_parami, GL_TEXTURE_2D, 0x2803, 0x812F);
    GL(SLOT_TEX_IMAGE_2D, t_tex_image, GL_TEXTURE_2D, 0, 0x1908, 64, 64, 0, 0x1908, 0x1401, px);
    return id;
}

/* ---- demo 1: 2D engine sprites (bound attribs, one MVP uniform, client arrays) ---- */
static const char *VS_SPRITE =
    "attribute vec4 a_position;\nattribute vec2 a_texCoord;\nattribute vec4 a_color;\n"
    "uniform mat4 u_MVPMatrix;\n"
    "varying lowp vec4 v_fragmentColor;\nvarying mediump vec2 v_texCoord;\n"
    "void main() {\n  gl_Position = u_MVPMatrix * a_position;\n"
    "  v_fragmentColor = a_color;\n  v_texCoord = a_texCoord;\n}\n";
static const char *FS_SPRITE =
    "precision lowp float;\nvarying vec4 v_fragmentColor;\nvarying vec2 v_texCoord;\n"
    "uniform sampler2D u_texture;\n"
    "void main() {\n  gl_FragColor = v_fragmentColor * texture2D(u_texture, v_texCoord);\n}\n";
static const char *VS_SOLID =
    "attribute vec4 a_position;\nattribute vec4 a_color;\nuniform mat4 u_MVPMatrix;\n"
    "varying lowp vec4 v_fragmentColor;\n"
    "void main() {\n  gl_Position = u_MVPMatrix * a_position;\n  v_fragmentColor = a_color;\n}\n";
static const char *FS_SOLID =
    "precision lowp float;\nvarying vec4 v_fragmentColor;\n"
    "void main() {\n  gl_FragColor = v_fragmentColor;\n}\n";
static const char *FS_TINT =
    "precision lowp float;\nvarying vec2 v_texCoord;\nuniform sampler2D u_texture;\nuniform vec4 u_color;\n"
    "void main() {\n  gl_FragColor = texture2D(u_texture, v_texCoord) * u_color;\n}\n";

typedef struct { float x, y; uint8_t c[4]; float u, v; } SprV;
static void sprite(float x, float y, float w, float h, const uint8_t c[4]) {
    static SprV q[4];
    float xs[4] = { x, x + w, x, x + w }, ys[4] = { y, y, y + h, y + h };
    float us[4] = { 0, 1, 0, 1 }, vs[4] = { 0, 0, 1, 1 };
    for (int i = 0; i < 4; i++) { q[i].x = xs[i]; q[i].y = ys[i]; memcpy(q[i].c, c, 4); q[i].u = us[i]; q[i].v = vs[i]; }
    GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, 0, 2, 0x1406, 0, sizeof(SprV), &q[0].x);
    GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, 1, 4, 0x1401, 1, sizeof(SprV), q[0].c);
    GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, 2, 2, 0x1406, 0, sizeof(SprV), &q[0].u);
    GL(SLOT_DRAW_ARRAYS, t_draw_arrays, 5, 0, 4);
}
static void demo_sprites(void) {
    static const char *bind[] = { "a_position", "a_color", "a_texCoord", NULL };
    uint32_t p_tex = mk_program(VS_SPRITE, FS_SPRITE, bind);
    uint32_t p_solid = mk_program(VS_SOLID, FS_SOLID, bind);
    uint32_t p_tint = mk_program(VS_SPRITE, FS_TINT, bind);
    uint32_t sky = mk_tex(0), crate = mk_tex(1), sun = mk_tex(2);
    float mvp[16];
    ortho(mvp, 0, 240, 0, 432);
    sw_clear_color(0.1f, 0.1f, 0.1f, 1);
    GL(SLOT_VIEWPORT, t_rect, 0, 0, 240, 432);
    GL(SLOT_CLEAR, t_u32, GL_COLOR_BUFFER_BIT);
    for (int i = 0; i < 3; i++) GL(SLOT_ENABLE_VAA, t_u32, (uint32_t)i);
    GL(SLOT_ENABLE, t_u32, 0x0BE2);
    GL(SLOT_BLEND_FUNC, t_blend, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    static const uint8_t white[4] = { 255, 255, 255, 255 }, grass[4] = { 70, 170, 60, 255 },
                         red[4] = { 255, 140, 140, 255 }, blue[4] = { 150, 170, 255, 255 };

    GL(SLOT_USE_PROGRAM, t_u32, p_tex);
    GL(SLOT_UNIFORM_MAT4FV, t_umat4, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p_tex, "u_MVPMatrix"), 1, 0, mvp);
    GL(SLOT_UNIFORM_1I, t_u1i, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p_tex, "u_texture"), 0);
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, sky);
    sprite(0, 120, 240, 312, white);
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, sun);
    sprite(150, 330, 64, 64, white);

    GL(SLOT_USE_PROGRAM, t_u32, p_solid);
    GL(SLOT_UNIFORM_MAT4FV, t_umat4, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p_solid, "u_MVPMatrix"), 1, 0, mvp);
    sprite(0, 0, 240, 120, grass);

    GL(SLOT_USE_PROGRAM, t_u32, p_tex);
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, crate);
    sprite(30, 110, 56, 56, white);
    sprite(90, 110, 56, 56, red);
    sprite(60, 166, 56, 56, blue);

    GL(SLOT_USE_PROGRAM, t_u32, p_tint);
    GL(SLOT_UNIFORM_MAT4FV, t_umat4, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p_tint, "u_MVPMatrix"), 1, 0, mvp);
    GL(SLOT_UNIFORM_1I, t_u1i, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p_tint, "u_texture"), 0);
    GL(SLOT_UNIFORM_4F, t_u4f, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p_tint, "u_color"), 0.3f, 1.0f, 0.4f, 1.0f);
    sprite(160, 110, 56, 56, white);
}


/* ---- demo 0: QuartzCore-style names the shim already knows (harness self-check) ---- */
static const char *VS_QC =
    "attribute vec4 vertex_position;\nattribute vec4 vertex_color;\nattribute vec2 vertex_texcoord0;\n"
    "uniform mat4 vertex_matrix;\nvarying vec4 color;\nvarying vec2 t0;\n"
    "void main() {\n  gl_Position = vertex_matrix * vertex_position;\n  color = vertex_color;\n  t0 = vertex_texcoord0;\n}\n";
static const char *FS_QC =
    "uniform sampler2D texture0;\nvarying lowp vec4 color;\nvarying lowp vec2 t0;\n"
    "void main() {\n  lowp vec4 s0 = texture2D(texture0, t0);\n  gl_FragColor = color * s0;\n}\n";
static void demo_qc(void) {
    static const char *bind[] = { "vertex_position", "vertex_color", "vertex_texcoord0", NULL };
    uint32_t p = mk_program(VS_QC, FS_QC, bind);
    uint32_t sky = mk_tex(0), crate = mk_tex(1), sun = mk_tex(2);
    float mvp[16];
    ortho(mvp, 0, 240, 0, 432);
    sw_clear_color(0.1f, 0.1f, 0.1f, 1);
    GL(SLOT_VIEWPORT, t_rect, 0, 0, 240, 432);
    GL(SLOT_CLEAR, t_u32, GL_COLOR_BUFFER_BIT);
    for (int i = 0; i < 3; i++) GL(SLOT_ENABLE_VAA, t_u32, (uint32_t)i);
    GL(SLOT_ENABLE, t_u32, 0x0BE2);
    GL(SLOT_BLEND_FUNC, t_blend, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    static const uint8_t white[4] = { 255, 255, 255, 255 }, red[4] = { 255, 140, 140, 255 };
    GL(SLOT_USE_PROGRAM, t_u32, p);
    GL(SLOT_UNIFORM_MAT4FV, t_umat4, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p, "vertex_matrix"), 1, 0, mvp);
    GL(SLOT_UNIFORM_1I, t_u1i, GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p, "texture0"), 0);
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, sky);
    sprite(0, 120, 240, 312, white);
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, sun);
    sprite(150, 330, 64, 64, white);
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, crate);
    sprite(30, 110, 56, 56, white);
    sprite(90, 110, 56, 56, red);
}

/* ---- demo 2: engine that asks the driver which attributes/uniforms exist (VBOs + indices) ---- */
static const char *VS_Q =
    "attribute vec4 aPosition;\nattribute vec4 aColor;\nattribute vec2 aTexCoords;\n"
    "uniform mat4 uMvpMatrix;\nvarying lowp vec4 vColor;\nvarying lowp vec2 vTexCoords;\n"
    "void main() {\n  gl_Position = uMvpMatrix * aPosition;\n  vColor = aColor;\n  vTexCoords = aTexCoords;\n}\n";
static const char *FS_Q =
    "uniform lowp sampler2D uTexture;\nvarying lowp vec4 vColor;\nvarying lowp vec2 vTexCoords;\n"
    "void main() {\n  gl_FragColor = texture2D(uTexture, vTexCoords) * vColor;\n}\n";
static void demo_query(void) {
    uint32_t p = mk_program(VS_Q, FS_Q, NULL);
    int loc_pos = -1, loc_col = -1, loc_tc = -1, loc_mvp = -1, loc_tex = -1, n = 0;
    char name[64];
    int len = 0, size = 0; uint32_t type = 0;
    GL(SLOT_GET_PROGRAMIV, t_getiv, p, 0x8B89 /* ACTIVE_ATTRIBUTES */, &n);
    for (int i = 0; i < n; i++) {
        name[0] = 0;
        GL(H_SLOT_GET_ACTIVE_ATTRIB, t_get_active, p, (uint32_t)i, sizeof(name), &len, &size, &type, name);
        int l = GL(SLOT_GET_ATTRIB_LOC, t_get_loc, p, name);
        if (!strcmp(name, "aPosition")) loc_pos = l;
        if (!strcmp(name, "aColor")) loc_col = l;
        if (!strcmp(name, "aTexCoords")) loc_tc = l;
    }
    n = 0;
    GL(SLOT_GET_PROGRAMIV, t_getiv, p, 0x8B86 /* ACTIVE_UNIFORMS */, &n);
    for (int i = 0; i < n; i++) {
        name[0] = 0;
        GL(H_SLOT_GET_ACTIVE_UNIFORM, t_get_active, p, (uint32_t)i, sizeof(name), &len, &size, &type, name);
        int l = GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p, name);
        if (!strcmp(name, "uMvpMatrix")) loc_mvp = l;
        if (!strcmp(name, "uTexture")) loc_tex = l;
    }
    printf("  query demo: attribs pos=%d col=%d tc=%d, uniforms mvp=%d tex=%d\n",
           loc_pos, loc_col, loc_tc, loc_mvp, loc_tex);

    typedef struct { float x, y, r, g, b, a, u, v; } QV;
    static QV verts[4 * 12];
    static uint16_t idx[6 * 12];
    for (int t = 0; t < 12; t++) {
        float x = 20 + (t % 3) * 70, y = 40 + (t / 3) * 95;
        float r = (t % 3) / 2.0f, g = (t / 3) / 3.0f, b = 1 - r * 0.5f;
        for (int k = 0; k < 4; k++) {
            QV *q = &verts[t * 4 + k];
            q->x = x + (k & 1) * 60; q->y = y + (k >> 1) * 80;
            q->r = 0.4f + r * 0.6f; q->g = 0.4f + g * 0.6f; q->b = b; q->a = 1;
            q->u = (float)(k & 1); q->v = (float)(k >> 1);
        }
        uint16_t i0 = (uint16_t)(t * 4);
        uint16_t tri[6] = { i0, (uint16_t)(i0 + 1), (uint16_t)(i0 + 2), (uint16_t)(i0 + 1), (uint16_t)(i0 + 3), (uint16_t)(i0 + 2) };
        memcpy(&idx[t * 6], tri, sizeof(tri));
    }
    uint32_t vbo = sw_gen_id() + 100, ibo = sw_gen_id() + 100;
    GL(SLOT_BIND_BUFFER, t_bind, 0x8892, vbo);
    GL(SLOT_BUFFER_DATA, t_buffer_data, 0x8892, (intptr_t)sizeof(verts), verts, 0x88E4);
    GL(SLOT_BIND_BUFFER, t_bind, 0x8893, ibo);
    GL(SLOT_BUFFER_DATA, t_buffer_data, 0x8893, (intptr_t)sizeof(idx), idx, 0x88E4);
    uint32_t tile = mk_tex(3);
    float mvp[16];
    ortho(mvp, 0, 240, 0, 432);
    sw_clear_color(0.15f, 0.12f, 0.2f, 1);
    GL(SLOT_VIEWPORT, t_rect, 0, 0, 240, 432);
    GL(SLOT_CLEAR, t_u32, GL_COLOR_BUFFER_BIT);
    GL(SLOT_USE_PROGRAM, t_u32, p);
    if (loc_mvp >= 0) GL(SLOT_UNIFORM_MAT4FV, t_umat4, loc_mvp, 1, 0, mvp);
    if (loc_tex >= 0) GL(SLOT_UNIFORM_1I, t_u1i, loc_tex, 0);
    GL(SLOT_BIND_TEXTURE, t_bind, GL_TEXTURE_2D, tile);
    if (loc_pos >= 0) { GL(SLOT_ENABLE_VAA, t_u32, (uint32_t)loc_pos);
        GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, (uint32_t)loc_pos, 2, 0x1406, 0, sizeof(QV), (const void *)0); }
    if (loc_col >= 0) { GL(SLOT_ENABLE_VAA, t_u32, (uint32_t)loc_col);
        GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, (uint32_t)loc_col, 4, 0x1406, 0, sizeof(QV), (const void *)8); }
    if (loc_tc >= 0) { GL(SLOT_ENABLE_VAA, t_u32, (uint32_t)loc_tc);
        GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, (uint32_t)loc_tc, 2, 0x1406, 0, sizeof(QV), (const void *)24); }
    GL(SLOT_DRAW_ELEMENTS, t_draw_elems, 4, 6 * 12, 0x1403, (const void *)0);
}

/* ---- demo 3: sample-code style, separate projection and model-view uniforms ---- */
static const char *VS_PMV =
    "attribute vec4 position;\nattribute vec4 color;\nvarying vec4 colorVarying;\n"
    "uniform mat4 projection;\nuniform mat4 modelView;\n"
    "void main() {\n  gl_Position = projection * modelView * position;\n  colorVarying = color;\n}\n";
static const char *FS_PMV =
    "varying lowp vec4 colorVarying;\nvoid main() {\n  gl_FragColor = colorVarying;\n}\n";
static void demo_pmv(void) {
    uint32_t p = mk_program(VS_PMV, FS_PMV, NULL);
    int lp = GL(SLOT_GET_ATTRIB_LOC, t_get_loc, p, "position");
    int lc = GL(SLOT_GET_ATTRIB_LOC, t_get_loc, p, "color");
    int up = GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p, "projection");
    int um = GL(SLOT_GET_UNIFORM_LOC, t_get_loc, p, "modelView");
    printf("  sample demo: attribs position=%d color=%d, uniforms projection=%d modelView=%d\n", lp, lc, up, um);
    static float fan[8 * 2], cols[8 * 4];
    fan[0] = fan[1] = 0;
    cols[0] = cols[1] = cols[2] = cols[3] = 1;
    for (int i = 0; i < 7; i++) {
        float a = i * 3.14159265f / 3;
        fan[2 + i * 2] = cosf(a); fan[3 + i * 2] = sinf(a);
        cols[4 + i * 4] = 0.5f + 0.5f * cosf(a); cols[5 + i * 4] = 0.5f + 0.5f * sinf(a);
        cols[6 + i * 4] = 0.8f; cols[7 + i * 4] = 1;
    }
    float proj[16], mv[16];
    ortho(proj, -1.2f, 1.2f, -2.16f, 2.16f);
    sw_clear_color(0.05f, 0.05f, 0.08f, 1);
    GL(SLOT_VIEWPORT, t_rect, 0, 0, 240, 432);
    GL(SLOT_CLEAR, t_u32, GL_COLOR_BUFFER_BIT);
    GL(SLOT_USE_PROGRAM, t_u32, p);
    GL(SLOT_UNIFORM_MAT4FV, t_umat4, up, 1, 0, proj);
    if (lp >= 0) { GL(SLOT_ENABLE_VAA, t_u32, (uint32_t)lp); GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, (uint32_t)lp, 2, 0x1406, 0, 0, fan); }
    if (lc >= 0) { GL(SLOT_ENABLE_VAA, t_u32, (uint32_t)lc); GL(SLOT_VERTEX_ATTRIB_PTR, t_vap, (uint32_t)lc, 4, 0x1406, 0, 0, cols); }
    float spots[4][4] = { { 0, 1.1f, 15, 0.8f }, { -0.55f, -0.4f, 40, 0.45f }, { 0.55f, -0.4f, 70, 0.45f }, { 0, -1.5f, 0, 0.35f } };
    for (int i = 0; i < 4; i++) {
        rot_trans(mv, spots[i][2], spots[i][0], spots[i][1], spots[i][3]);
        GL(SLOT_UNIFORM_MAT4FV, t_umat4, um, 1, 0, mv);
        GL(SLOT_DRAW_ARRAYS, t_draw_arrays, 6, 0, 8);
    }
}

static int mock_create_ctx(void *sg, void **disp, void **disp2, void **ctx_out) {
    (void)sg; (void)disp; (void)disp2;
    *ctx_out = sw_ctx();
    return 1;
}

static void run(const char *outdir, const char *name, void (*fn)(void)) {
    static void *table[SW_SLOTS + 8];
    char path[512];
    for (int i = 0; i < MAX_CTXS; i++) if (gCtxTable[i]) { free(gCtxTable[i]); gCtxTable[i] = NULL; }
    memset(gVboMeta, 0, sizeof(gVboMeta));
    D = table + 4;
    ((uint32_t *)table)[0] = 0;
    sw_install(D);
    *(uint32_t *)((uint8_t *)D - 0x0c) = 2;    /* GLES 2.0 context */
    *(uint32_t *)((uint8_t *)D - 0x08) = 2;
    gHwCreateCtx = mock_create_ctx;
    void *ctx = NULL;
    if (!wrap_create_context_ex(NULL, D, NULL, &ctx, 2) || !ctx) { printf("create failed\n"); exit(1); }
    C = ctx;
    printf("%s\n", name);
    fn();
    GL0(SLOT_FLUSH, void (*)(void *));
    snprintf(path, sizeof(path), "%s/%s.ppm", outdir, name);
    sw_write_ppm(path);
}

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : ".";
    run(out, "0-selfcheck", demo_qc);
    run(out, "1-sprites", demo_sprites);
    run(out, "2-query", demo_query);
    run(out, "3-sample", demo_pmv);
    return 0;
}
