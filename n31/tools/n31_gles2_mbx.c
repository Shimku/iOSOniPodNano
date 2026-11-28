/*
 * n31_gles2_mbx.c -> /System/Library/Frameworks/OpenGLES.framework/MBXGLEngine.bundle/MBXGLEngine
 *
 * Lightweight OpenGL ES 2.0 -> PowerVR MBX Lite (GLES 1.1) hardware accelerator wrapper!
 *
 * Wraps Apple's extracted standalone MBXGLEngine_hw (PowerVR MBX Lite HW driver):
 *  - For GLES 1.1 contexts (api == 1): 100% direct passthrough with ZERO overhead.
 *  - For GLES 2.0 contexts (api == 2, used by iOS 4.3.5 / 5.1.1 / 6.1.6 / 7.1.2 QuartzCore):
 *    Leaves all ~40 core HW functions (glBindTexture, glTexImage2D, glBindFramebuffer,
 *    glFramebufferTexture2D, glViewport, glScissor, glBlendFunc, glClear, glBufferData,
 *    glMapBufferOES, glFlush, glFinish, IOSurface attach/present, etc.) pointing DIRECTLY
 *    at MBXGLEngine_hw, and translates only the ~20 shader/uniform/attrib/draw slots to
 *    PowerVR MBX Lite's hardware fixed-function pipeline (GL_PROJECTION, GL_TEXTURE,
 *    GL_VERTEX_ARRAY, GL_COLOR_ARRAY, GL_TEXTURE_COORD_ARRAY, GL_TEX_ENV / GL_COMBINE).
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern void *dlopen(const char *path, int mode);
extern void *dlsym(void *handle, const char *symbol);
extern int open(const char *path, int oflag, ...);
extern int close(int fd);

/* GL constants */
#define GL_FALSE                     0
#define GL_TRUE                      1
#define GL_TEXTURE_2D                0x0DE1
#define GL_TEXTURE_RECTANGLE_EXT     0x84F5
#define GL_TEXTURE0                  0x84C0
#define GL_TEXTURE1                  0x84C1
#define GL_MODELVIEW                 0x1700
#define GL_PROJECTION                0x1701
#define GL_TEXTURE                   0x1702
#define GL_VERTEX_ARRAY              0x8074
#define GL_COLOR_ARRAY               0x8076
#define GL_TEXTURE_COORD_ARRAY       0x8078
#define GL_TEXTURE_ENV               0x2300
#define GL_TEXTURE_ENV_MODE          0x2200
#define GL_TEXTURE_ENV_COLOR         0x2201
#define GL_REPLACE                   0x1E01
#define GL_MODULATE                  0x2100
#define GL_ADD                       0x0104
#define GL_COMBINE                   0x8570
#define GL_COMBINE_RGB               0x8571
#define GL_COMBINE_ALPHA             0x8572
#define GL_SRC0_RGB                  0x8580
#define GL_SRC1_RGB                  0x8581
#define GL_SRC2_RGB                  0x8582
#define GL_SRC0_ALPHA                0x8588
#define GL_SRC1_ALPHA                0x8589
#define GL_SRC2_ALPHA                0x858A
#define GL_OPERAND0_RGB              0x8590
#define GL_OPERAND1_RGB              0x8591
#define GL_OPERAND2_RGB              0x8592
#define GL_OPERAND0_ALPHA            0x8598
#define GL_OPERAND1_ALPHA            0x8599
#define GL_OPERAND2_ALPHA            0x859A
#define GL_SRC_COLOR                 0x0300
#define GL_ONE_MINUS_SRC_COLOR       0x0301
#define GL_SRC_ALPHA                 0x0302
#define GL_ONE_MINUS_SRC_ALPHA       0x0303
#define GL_CONSTANT                  0x8576
#define GL_PRIMARY_COLOR             0x8577
#define GL_PREVIOUS                  0x8578
#define GL_INTERPOLATE               0x8575
#define GL_SUBTRACT                  0x84E7
#define GL_VENDOR                    0x1F00
#define GL_RENDERER                  0x1F01
#define GL_VERSION                   0x1F02
#define GL_EXTENSIONS                0x1F03
#define GL_VERTEX_SHADER             0x8B31
#define GL_FRAGMENT_SHADER           0x8B30
#define GL_COMPILE_STATUS            0x8B81
#define GL_LINK_STATUS               0x8B82
#define GL_INFO_LOG_LENGTH           0x8B84
#define GL_CURRENT_PROGRAM           0x8B8D
#define GL_MAX_VERTEX_ATTRIBS        0x8869
#define GL_ACTIVE_UNIFORMS           0x8B86
#define GL_ACTIVE_UNIFORM_MAX_LENGTH 0x8B87
#define GL_ACTIVE_ATTRIBUTES         0x8B89
#define GL_ACTIVE_ATTRIBUTE_MAX_LENGTH 0x8B8A
#define GL_MAX_TEXTURE_IMAGE_UNITS   0x8872
#define GL_MAX_COMBINED_TEX_UNITS    0x8B4D
#define GL_MAX_VERTEX_TEX_UNITS      0x8B4C
#define GL_MAX_VARYING_VECTORS       0x8DFC
#define GL_MAX_VERTEX_UNIFORM_VECS   0x8DFB
#define GL_MAX_FRAGMENT_UNIFORM_VECS 0x8DFD
#define GL_SHADER_COMPILER           0x8DFA
#define GL_NUM_SHADER_BINARY_FORMATS 0x8DF9
#define GL_UNSIGNED_BYTE             0x1401
#define GL_FLOAT                     0x1406
#define GL_ARRAY_BUFFER              0x8892
#define GL_ELEMENT_ARRAY_BUFFER      0x8893
#define GL_BLEND                     0x0BE2
#define GL_SCISSOR_TEST              0x0C11
#define GL_COLOR_BUFFER_BIT          0x4000
#define GL_ZERO                      0
#define GL_ONE                       1

/* OpenGLES.framework GLIFunctionDispatch slot indices (verified against iOS 4.3.5 & 6.1.6 DSC) */
enum {
    SLOT_BIND_TEXTURE          = 5,
    SLOT_BLEND_FUNC            = 7,
    SLOT_CLEAR                 = 10,
    SLOT_COLOR4F               = 37,
    SLOT_COLOR_POINTER         = 51,
    SLOT_DELETE_TEXTURES       = 59,
    SLOT_DISABLE               = 63,
    SLOT_DISABLE_CLIENT_STATE  = 64,
    SLOT_DRAW_ARRAYS           = 65,
    SLOT_DRAW_ELEMENTS         = 67,
    SLOT_ENABLE                = 72,
    SLOT_ENABLE_CLIENT_STATE   = 73,
    SLOT_FINISH                = 89,
    SLOT_FLUSH                 = 90,
    SLOT_GET_ERROR             = 102,
    SLOT_GET_INTEGERV          = 104,
    SLOT_GET_STRING            = 117,
    SLOT_LOAD_IDENTITY         = 157,
    SLOT_LOAD_MATRIXF          = 159,
    SLOT_MATRIX_MODE           = 174,
    SLOT_PIXEL_STOREI          = 195,
    SLOT_SCISSOR               = 251,
    SLOT_TEXCOORD_POINTER      = 289,
    SLOT_TEXENVF               = 290,
    SLOT_TEXENVFV              = 291,
    SLOT_TEXENVI               = 292,
    SLOT_TEX_IMAGE_2D          = 301,
    SLOT_TEX_PARAMF            = 302,
    SLOT_TEX_PARAMFV           = 303,
    SLOT_TEX_PARAMI            = 304,
    SLOT_TEX_PARAMIV           = 305,
    SLOT_TEX_SUB_IMAGE_2D      = 307,
    SLOT_VERTEX_POINTER        = 334,
    SLOT_VIEWPORT              = 335,
    SLOT_BLEND_FUNC_SEPARATE   = 336,
    SLOT_BLEND_EQUATION        = 338,
    SLOT_CLIENT_ACTIVE_TEXTURE = 341,
    SLOT_ACTIVE_TEXTURE        = 342,
    SLOT_BLEND_EQ_SEPARATE     = 458,
    SLOT_FINISH_OBJECT_APPLE   = 470,
    SLOT_VERTEX_ATTRIB_4F      = 485,
    SLOT_VERTEX_ATTRIB_4FV     = 503,
    SLOT_VERTEX_ATTRIB_PTR     = 511,
    SLOT_ENABLE_VAA            = 512,
    SLOT_DISABLE_VAA           = 513,
    SLOT_DELETE_OBJECT         = 591, /* shared by glDeleteShader & glDeleteProgram */
    SLOT_CREATE_SHADER         = 594,
    SLOT_SHADER_SOURCE         = 595,
    SLOT_COMPILE_SHADER        = 596,
    SLOT_CREATE_PROGRAM        = 597,
    SLOT_ATTACH_SHADER         = 598,
    SLOT_LINK_PROGRAM          = 599,
    SLOT_USE_PROGRAM           = 600,
    SLOT_UNIFORM_1F            = 602,
    SLOT_UNIFORM_2F            = 603,
    SLOT_UNIFORM_3F            = 604,
    SLOT_UNIFORM_4F            = 605,
    SLOT_UNIFORM_1I            = 606,
    SLOT_UNIFORM_1FV           = 610,
    SLOT_UNIFORM_2FV           = 611,
    SLOT_UNIFORM_3FV           = 612,
    SLOT_UNIFORM_4FV           = 613,
    SLOT_UNIFORM_1IV           = 614,
    SLOT_UNIFORM_MAT3FV        = 619,
    SLOT_UNIFORM_MAT4FV        = 620,
    SLOT_GET_UNIFORM_LOC       = 625,
    SLOT_BIND_ATTRIB_LOC       = 630,
    SLOT_GET_ATTRIB_LOC        = 632,
    /* Not verified against a DSC: placed by the GLIFunctionDispatch order
     * (..., get_uniform_location 625, get_active_uniform, get_uniformfv,
     * get_uniformiv, get_shader_source, bind_attrib_location 630,
     * get_active_attrib, get_attrib_location 632), which every verified slot
     * from 591 to 632 above follows. */
    SLOT_GET_ACTIVE_UNIFORM    = 626,
    SLOT_GET_ACTIVE_ATTRIB     = 631,
    SLOT_BIND_BUFFER           = 642,
    SLOT_DELETE_BUFFERS        = 643,
    SLOT_BUFFER_DATA           = 646,
    SLOT_BUFFER_SUB_DATA       = 647,
    SLOT_MAP_BUFFER_OES        = 649,
    SLOT_UNMAP_BUFFER_OES      = 650,
    SLOT_GET_SHADERIV          = 657,
    SLOT_GET_PROGRAMIV         = 658,
    SLOT_GET_SHADER_LOG        = 659,
    SLOT_GET_PROGRAM_LOG       = 660,
    SLOT_BIND_FRAMEBUFFER      = 672,
    SLOT_FRAMEBUFFER_TEX2D     = 677,
    SLOT_DISCARD_FB_HW         = 838, /* MBXGLEngine_hw (iOS 4.2.1) _glDiscardFramebufferEXT_Exec */
    SLOT_FB_PARAM_APPLE        = 868,
    /* iOS 6+ GLI-only extended slots (never touch on iOS 4/5 EGL contexts!) */
    SLOT_BIND_VAO_IOS6         = 768,
    SLOT_DELETE_VAOS_IOS6      = 769,
    SLOT_GEN_VAOS_IOS6         = 770,
    SLOT_MAP_BUF_RANGE_IOS6    = 787,
    SLOT_FLUSH_BUF_RANGE_IOS6  = 788,
    SLOT_PUSH_MARKER_IOS6      = 809,
    SLOT_POP_MARKER_IOS6       = 810,
    SLOT_PROG_UNIF_1I_IOS6     = 821,
    SLOT_PROG_UNIF_1F_IOS6     = 825,
    SLOT_PROG_UNIF_2F_IOS6     = 826,
    SLOT_PROG_UNIF_1IV_IOS6    = 829,
    SLOT_PROG_UNIF_1FV_IOS6    = 833,
    SLOT_PROG_UNIF_2FV_IOS6    = 834,
    SLOT_PROG_UNIF_3FV_IOS6    = 835,
    SLOT_PROG_UNIF_4FV_IOS6    = 836,
    SLOT_PROG_UNIF_MAT3_IOS6   = 838,
    SLOT_PROG_UNIF_MAT4_IOS6   = 839,
    SLOT_DISCARD_FB_EXT        = 901,
    SLOT_FB_PARAM_APPLE_IOS6   = 902,
    SLOT_RESOLVE_MSFB_IOS6     = 904,
    SLOT_FENCE_SYNC_APPLE      = 905,
    SLOT_DELETE_SYNC_APPLE     = 907,
    SLOT_CLIENT_WAIT_SYNC      = 908,
    SLOT_WAIT_SYNC_APPLE       = 909,
    /* iOS 7+ GLI extended slots (OpenGLES ES3-capable dispatch table) */
    SLOT_BIND_VAO_IOS7         = 768,
    SLOT_DELETE_VAOS_IOS7      = 769,
    SLOT_GEN_VAOS_IOS7         = 770,
    SLOT_FENCE_SYNC_IOS7       = 779,
    SLOT_DELETE_SYNC_IOS7      = 781,
    SLOT_CLIENT_WAIT_SYNC_IOS7 = 782,
    SLOT_WAIT_SYNC_IOS7        = 783,
    SLOT_MAP_BUF_RANGE_IOS7    = 795,
    SLOT_FLUSH_BUF_RANGE_IOS7  = 796,
    SLOT_PUSH_MARKER_IOS7      = 817,
    SLOT_POP_MARKER_IOS7       = 818,
    SLOT_DISCARD_FB_IOS7       = 1023,
    SLOT_FB_PARAM_APPLE_IOS7   = 1024,
    SLOT_RESOLVE_MSFB_IOS7     = 1026,
};

/* Uniform semantic IDs returned by glGetUniformLocation */
enum {
    ULOC_VERTEX_MATRIX = 1,
    ULOC_TEXMAT0       = 2,
    ULOC_TEXMAT1       = 3,
    ULOC_TEXMAT2       = 4,
    ULOC_TEXTURE0      = 5,
    ULOC_TEXTURE1      = 6,
    ULOC_TEXTURE2      = 7,
    ULOC_FUNCTION_ARG  = 8,
    ULOC_OFFSET0       = 9,
    ULOC_OFFSET1       = 10,
    ULOC_OFFSET2       = 11,
    ULOC_OFFSET3       = 12,
    ULOC_OFFSET4       = 13,
    ULOC_OFFSET5       = 14,
    ULOC_OFFSET6       = 15,
    ULOC_OFFSET7       = 16,
    ULOC_WEIGHT0       = 17,
    ULOC_WEIGHT1       = 18,
    ULOC_UNKNOWN       = 19,
    /* app shaders (non-QuartzCore names) */
    ULOC_VMAT_PART0    = 20, /* first matrix in "gl_Position = A * B * C * attr" */
    ULOC_VMAT_PART1    = 21,
    ULOC_VMAT_PART2    = 22,
    ULOC_UCOLOR        = 23, /* vec4 uniform multiplied into gl_FragColor */
};

/* Blur kernel layouts used by iOS 7/8/9/10 QuartzCore & CoreImage */
enum {
    BLUR_NONE     = 0,
    BLUR_SYM_ODD  = 1, /* center (0,0)*w[0] + pairs +/-offset[k-1]*w[k] */
    BLUR_SYM_EVEN = 2, /* pairs +/-offset[k]*w[k] */
    BLUR_ASYM4    = 3, /* 4 taps +offset[k]*w[k] */
    BLUR_BOX8     = 4, /* 8 taps +/-offset[0,3,5,6] * 0.125 */
};

/* Parsed QuartzCore fragment shader modes */
enum {
    FRAG_COLOR = 0,
    FRAG_S0,
    FRAG_COLOR_MUL_S0,
    FRAG_COLOR_MUL_S0A,
    FRAG_COLOR_MUL_INV_S0A,
    FRAG_COLOR_MUL_S0_S1A,
    FRAG_COLOR_MUL_S0_INV_S1A,
    FRAG_MIX_S1_S0_CA,
    FRAG_MIX_COLOR_S0_FX,
    FRAG_ADD_COLOR_S0A,
    FRAG_SUB_COLOR_S0A,
    FRAG_BLUR,
    FRAG_ZERO,
};

/* Sample modifier flags */
#define SMOD_NORMAL      0
#define SMOD_OPAQUE_RGB  1 /* vec4(t.rgb, 1.) */
#define SMOD_ALPHA_ONLY  2 /* vec4(0., 0., 0., t.a) or vec4(0., 0., 0., t.r) */
#define SMOD_ALPHA_SPLAT 3 /* vec4(t.a) or vec4(t.r) */
#define SMOD_OPAQUE_GRAY 4 /* vec4(t.rrr, 1.) from GL_RED_EXT mapped to GL_ALPHA */

#define MAX_SHADERS  64
#define MAX_PROGRAMS 64
#define MAX_ATTRIBS  8

/* Declarations parsed from app shaders, so names other than QuartzCore's
 * ("a_position", "u_MVPMatrix", "u_texture", ...) can be mapped to the
 * fixed-function pipeline and listed by glGetActiveAttrib/Uniform. */
#define MAX_DECLS     16
#define DECL_NAME_LEN 32
typedef struct {
    char     name[DECL_NAME_LEN];
    uint32_t type;
    uint8_t  is_attr;
} N31Decl;
typedef struct {
    N31Decl  d[MAX_DECLS];
    uint8_t  n;
    uint8_t  npos;                         /* matrices in the gl_Position product */
    char     pos_mat[3][DECL_NAME_LEN];
    char     ucolor[DECL_NAME_LEN];        /* vec4 uniform in the gl_FragColor expression */
    char     sampler[2][DECL_NAME_LEN];    /* sampler2D uniforms in declaration order */
    uint8_t  nsamp;
    uint8_t  frag_vec4_varying;            /* fragment shader reads a vec3/vec4 varying */
} N31Decls;

typedef struct {
    int used;
    uint32_t type; /* GL_VERTEX_SHADER or GL_FRAGMENT_SHADER */
    int frag_mode;
    uint8_t blur_kind;
    uint8_t s0_mod;
    uint8_t s1_mod;
    uint8_t has_t0;
    uint8_t has_t1;
    N31Decls decls;
} N31Shader;

typedef struct {
    int used;
    int frag_mode;
    uint8_t blur_kind;
    uint8_t s0_mod;
    uint8_t s1_mod;
    uint8_t has_t0;
    uint8_t has_t1;
    int8_t attr_pos;
    int8_t attr_col;
    int8_t attr_tc0;
    int8_t attr_tc1;
    int8_t attr_tc2;
    /* Per-program uniforms (GL spec: uniforms are per-program state!) */
    float vertex_matrix[16];
    float texmat0[4];
    float texmat1[4];
    float func_arg[4];
    float blur_offsets[8][2];
    float blur_weights[8];
    uint8_t blur_num_offsets;
    uint8_t blur_num_weights;
    int tex0_unit;
    int tex1_unit;
    uint8_t has_vmat;
    uint8_t has_tm0;
    uint8_t has_tm1;
    /* app shaders */
    N31Decls decls;
    float vm_part[3][16];
    float ucolor[4];
    uint8_t has_ucolor;
} N31Program;

typedef struct {
    int enabled;
    int size;
    uint32_t type;
    uint8_t normalized;
    int stride;
    const void *ptr;
    uint32_t vbo;
    float const_val[4];
} N31Attrib;

typedef void (*fn_active_tex_t)(void *, uint32_t);
typedef void (*fn_blend_func_t)(void *, uint32_t, uint32_t);
typedef void (*fn_bind_buf_t)(void *, uint32_t, uint32_t);
typedef void (*fn_buffer_data_t)(void *, uint32_t, intptr_t, const void *, uint32_t);
typedef void (*fn_buffer_sub_data_t)(void *, uint32_t, intptr_t, intptr_t, const void *);
typedef uint8_t (*fn_unmap_buf_t)(void *, uint32_t);
typedef void (*fn_bind_tex_t)(void *, uint32_t, uint32_t);
typedef void (*fn_del_tex_t)(void *, int, const uint32_t *);
typedef void (*fn_tex_parami_t)(void *, uint32_t, uint32_t, int);
typedef void (*fn_tex_paramf_t)(void *, uint32_t, uint32_t, float);
typedef void (*fn_tex_paramiv_t)(void *, uint32_t, uint32_t, const int *);
typedef void (*fn_tex_paramfv_t)(void *, uint32_t, uint32_t, const float *);
typedef void (*fn_pixel_storei_t)(void *, uint32_t, int);
typedef void (*fn_tex_image_2d_t)(void *, uint32_t, int, int, int, int, int, uint32_t, uint32_t, const void *);
typedef void (*fn_tex_sub_image_2d_t)(void *, uint32_t, int, int, int, int, int, uint32_t, uint32_t, const void *);
typedef void (*fn_fb_tex2d_t)(void *, uint32_t, uint32_t, uint32_t, uint32_t, int);
typedef void (*fn_discard_fb_t)(void *, uint32_t, int, const uint32_t *);
typedef void (*fn_enable_t)(void *, uint32_t);
typedef void (*fn_matrix_mode_t)(void *, uint32_t);
typedef void (*fn_load_mat_t)(void *, const float *);
typedef void (*fn_load_id_t)(void *);
typedef void (*fn_vptr_t)(void *, int, uint32_t, int, const void *);
typedef void (*fn_color4f_t)(void *, float, float, float, float);
typedef void (*fn_texenvi_t)(void *, uint32_t, uint32_t, int);
typedef void (*fn_texenvfv_t)(void *, uint32_t, uint32_t, const float *);
typedef void (*fn_draw_arrays_t)(void *, uint32_t, int, int);
typedef void (*fn_draw_elems_t)(void *, uint32_t, int, uint32_t, const void *);
typedef const uint8_t *(*fn_get_string_t)(void *, uint32_t);
typedef void (*fn_get_intv_t)(void *, uint32_t, int *);
typedef void (*fn_finish_t)(void *);
typedef void (*fn_clear_t)(void *, uint32_t);
typedef void (*fn_rect4i_t)(void *, int, int, int, int);

typedef struct {
    void *hw_ctx;
    /* Saved real MBXGLEngine_hw entry points */
    fn_active_tex_t  hw_active_tex;
    fn_active_tex_t  hw_client_active_tex;
    fn_enable_t      hw_enable;
    fn_enable_t      hw_disable;
    fn_enable_t      hw_enable_cs;
    fn_enable_t      hw_disable_cs;
    fn_matrix_mode_t hw_matrix_mode;
    fn_load_mat_t    hw_load_matrixf;
    fn_load_id_t     hw_load_identity;
    fn_vptr_t        hw_vertex_ptr;
    fn_vptr_t        hw_texcoord_ptr;
    fn_vptr_t        hw_color_ptr;
    fn_color4f_t     hw_color4f;
    fn_texenvi_t     hw_texenvi;
    fn_texenvfv_t    hw_texenvfv;
    fn_draw_arrays_t hw_draw_arrays;
    fn_draw_elems_t  hw_draw_elems;
    fn_get_string_t  hw_get_string;
    fn_get_intv_t    hw_get_intv;
    fn_finish_t      hw_finish;
    fn_finish_t      hw_flush;
    fn_clear_t       hw_clear;
    fn_rect4i_t      hw_scissor;
    fn_rect4i_t      hw_viewport;
    fn_bind_buf_t    hw_bind_buf;
    fn_del_tex_t     hw_del_bufs;
    fn_buffer_data_t hw_buffer_data;
    fn_buffer_sub_data_t hw_buffer_sub_data;
    fn_unmap_buf_t   hw_unmap_buf;
    fn_blend_func_t  hw_blend_func;
    fn_bind_tex_t    hw_bind_tex;
    fn_del_tex_t     hw_del_tex;
    fn_tex_parami_t  hw_tex_parami;
    fn_tex_paramf_t  hw_tex_paramf;
    fn_tex_paramiv_t hw_tex_paramiv;
    fn_tex_paramfv_t hw_tex_paramfv;
    fn_pixel_storei_t hw_pixel_storei;
    fn_tex_image_2d_t hw_tex_image_2d;
    fn_tex_sub_image_2d_t hw_tex_sub_image_2d;
    fn_bind_buf_t    hw_bind_fb;
    fn_fb_tex2d_t    hw_fb_tex2d;
    fn_discard_fb_t  hw_discard_fb;

    int unpack_alignment;
    int unpack_row_length;
    int unpack_row_bytes;
    uint32_t client_active_tex;
    uint32_t array_buf;
    uint32_t elem_buf;
    uint32_t bound_vao;
    uint32_t next_vao_id;
    uint32_t unit_tex_id[2];
    uint8_t  unit_is_rect[2];
    uint8_t  blend_enabled;
    uint8_t  hw_blend_on;         /* actual HW GL_BLEND state (0 when ONE,ZERO opaque fast-path!) */
    uint8_t  hw_blend_func_valid;
    uint32_t hw_blend_src;
    uint32_t hw_blend_dst;
    uint8_t  scissor_enabled;
    uint8_t  hw_scissor_valid;
    uint8_t  hw_vp_valid;
    uint8_t  hw_sc_valid;
    int      vp_x, vp_y, vp_w, vp_h;
    int      sc_x, sc_y, sc_w, sc_h;
    uint32_t blend_src;
    uint32_t blend_dst;
    uint32_t current_prog;
    uint32_t bound_fb;
    uint32_t last_screen_fb;   /* last 240x432 swapchain FBO (detects double/triple-buffer swap!) */
    uint32_t fb_drawn_mask;
    uint64_t fb_present_mask;  /* FBOs drawn since last present / swapchain rotation */
    int      fb_present_high;  /* fallback flag for any FBO id >= 64 */
    uint32_t frame_seq;
    uint32_t frame_draws;
    uint32_t frame_blend_draws;
    uint32_t frame_opq_fast;
    uint32_t frame_twid_draws;
    uint32_t frame_rect_draws;
    uint8_t  promoted_this_frame;
    int state_dirty;
    int drew_since_flush;
    int cleared_since_flush;
    uint8_t translucent_drawn;    /* 1 once any blended quad has been drawn in current scene */
    /* Per-context GL1 state cache to avoid redundant GL1 calls on every quad */
    uint8_t  cached_mv_id;
    uint8_t  cached_proj_valid;
    uint8_t  cached_tex0_mode;    /* 0=unknown, 1=off, 2=2D, 3=RECT */
    uint8_t  cached_tex1_on;      /* 0=unknown, 1=off, 2=on */
    uint8_t  cached_vtx_cs;       /* 0=unknown, 1=off, 2=on */
    uint8_t  cached_col_cs;       /* 0=unknown, 1=off, 2=on */
    uint8_t  cached_tc0_cs;       /* 0=unknown, 1=off, 2=on */
    uint8_t  cached_col4_valid;
    uint8_t  cached_tm0_valid;    /* 0=unknown, 1=identity, 2=matrix */
    uint32_t cached_active_tex;
    uint32_t cached_client_tex;
    uint32_t cached_tex0_env_key;
    uint8_t  cached_vtx_ptr_valid;
    uint32_t cached_vtx_vbo;
    int      cached_vtx_size;
    uint32_t cached_vtx_type;
    int      cached_vtx_stride;
    const void *cached_vtx_ptr;
    uint8_t  cached_tc0_ptr_valid;
    uint32_t cached_tc0_vbo;
    int      cached_tc0_size;
    uint32_t cached_tc0_type;
    int      cached_tc0_stride;
    const void *cached_tc0_ptr;
    float    cached_proj[16];
    float    cached_col4[4];
    float    cached_tm0[4];       /* a*sx, b*sy, c*sx, d*sy */
    N31Attrib attribs[MAX_ATTRIBS];
    struct {
        uint32_t id;
        uint32_t elem_buf;
        N31Attrib attribs[MAX_ATTRIBS];
    } vaos[32];
    N31Shader shaders[MAX_SHADERS];
    N31Program programs[MAX_PROGRAMS];
} N31GL2Ctx;

#define MAX_VBO_META 256
#define VBO_HEAD_BYTES 128
typedef struct {
    uint32_t id;
    intptr_t size;
    void    *map_ptr;
    intptr_t map_off;
    intptr_t map_len;
    uint16_t head_len;
    uint8_t  head[VBO_HEAD_BYTES];
    intptr_t slice_off;
    uint16_t slice_len;
    uint8_t  slice[VBO_HEAD_BYTES];
} N31VboMeta;
static N31VboMeta gVboMeta[MAX_VBO_META];

static inline void vbo_shadow_write(N31VboMeta *m, intptr_t off, intptr_t len, const void *data) {
    if (!m || !data || len <= 0 || off < 0) return;
    if (off < VBO_HEAD_BYTES) {
        intptr_t end = off + len;
        if (end > VBO_HEAD_BYTES) end = VBO_HEAD_BYTES;
        memcpy(m->head + off, data, (size_t)(end - off));
        if (off <= (intptr_t)m->head_len && end > (intptr_t)m->head_len)
            m->head_len = (uint16_t)end;
    }
    if (off > 0) {
        intptr_t slen = (len > VBO_HEAD_BYTES) ? VBO_HEAD_BYTES : len;
        m->slice_off = off;
        m->slice_len = (uint16_t)slen;
        memcpy(m->slice, data, (size_t)slen);
    }
}

static inline int vbo_shadow_lookup(const N31VboMeta *vm, uintptr_t off,
                                    const uint8_t **out_base, uintptr_t *out_lim) {
    if (!vm) return 0;
    if (vm->head_len > 0 && off < (uintptr_t)vm->head_len) {
        *out_base = vm->head + off;
        *out_lim  = (uintptr_t)vm->head_len - off;
        return 1;
    }
    if (vm->slice_len > 0 && off >= (uintptr_t)vm->slice_off &&
        off < (uintptr_t)vm->slice_off + (uintptr_t)vm->slice_len) {
        uintptr_t rel = off - (uintptr_t)vm->slice_off;
        *out_base = vm->slice + rel;
        *out_lim  = (uintptr_t)vm->slice_len - rel;
        return 1;
    }
    return 0;
}

static N31VboMeta *vbo_find(uint32_t id, int create) {
    if (!id) return NULL;
    uint32_t h = (id * 2654435761u) & (MAX_VBO_META - 1);
    N31VboMeta *empty = NULL;
    for (int i = 0; i < MAX_VBO_META; i++) {
        N31VboMeta *m = &gVboMeta[(h + i) & (MAX_VBO_META - 1)];
        if (m->id == id) return m;
        if (m->id == 0) {
            if (!empty) empty = m;
            break;
        }
        if (m->id == 0xFFFFFFFFu && !empty) empty = m;
    }
    if (create && empty) {
        memset(empty, 0, sizeof(*empty));
        empty->id = id;
        return empty;
    }
    return NULL;
}

static int vbo_has_data(uint32_t id) {
    if (!id) return 0;
    N31VboMeta *m = vbo_find(id, 0);
    return (m && m->size > 0) ? 1 : 0;
}

static int is_gl1_pos_type(uint32_t t) {
    return (t == 0x1400u || t == 0x1402u || t == 0x1406u || t == 0x140Cu);
}

static int is_gl1_col_type(uint32_t t) {
    return (t == 0x1401u || t == 0x1406u || t == 0x140Cu);
}

static N31Attrib *ctx_attribs(N31GL2Ctx *st) {
    if (st->bound_vao) {
        for (int i = 0; i < 32; i++) {
            if (st->vaos[i].id == st->bound_vao)
                return st->vaos[i].attribs;
        }
    }
    return st->attribs;
}

#define MAX_CTXS 16
static N31GL2Ctx *gCtxTable[MAX_CTXS];
static N31GL2Ctx *gLastCtx = NULL;

#define MAX_IOSURF_TEX 512
#define N31_TWID_BUDGET_BYTES (1536u * 1024u)
typedef struct {
    uint32_t id;
    float w;
    float h;
    float pot_w;
    float pot_h;
    uint8_t is_rect;           /* 1 = IOSurface GL_TEXTURE_RECTANGLE_EXT, 0 = twiddled GL_TEXTURE_2D */
    uint8_t static_frames;     /* consecutive frames drawn with unchanged seed (promotes at >= 2) */
    uint8_t never_twid;        /* 1 = FBO target, dynamic/mutating, or ineligible; keep zero-copy RECT */
    uint8_t demotions;         /* mutation-triggered demotions; >= 3 permanently marks never_twid */
    uint8_t is_565;            /* 1 = 'L565' RGB565, 0 = 'BGRA' BGRA8888 */
    uint32_t twid_bytes;       /* GPU memory charged to gTwidTotalBytes */
    uint32_t iosurf_seed;      /* last observed/uploaded IOSurfaceGetSeed() */
    uint32_t last_frame;       /* frame_seq when last sampled (for LRU eviction) */
    uint32_t seed_check_frame; /* frame_seq when static_frames was last checked */
    void *iosurf_ref;          /* CFRetained IOSurfaceRef for promotion/seed sync/demotion */
} N31IosurfTex;

static N31IosurfTex gIosurfTex[MAX_IOSURF_TEX];
static uint32_t gTwidTotalBytes = 0;
static uint32_t gGl2FrameSeq = 1;
static void (*gFnCFRelease)(void *) = NULL;
static void *(*gFnCFRetain)(void *) = NULL;

static void release_iosurf_meta(N31IosurfTex *slot) {
    if (!slot) return;
    if (slot->iosurf_ref) {
        if (gFnCFRelease) gFnCFRelease(slot->iosurf_ref);
        slot->iosurf_ref = NULL;
    }
    if (slot->twid_bytes) {
        if (gTwidTotalBytes >= slot->twid_bytes) gTwidTotalBytes -= slot->twid_bytes;
        else gTwidTotalBytes = 0;
        slot->twid_bytes = 0;
    }
    slot->static_frames = 0;
    slot->never_twid = 0;
    slot->demotions = 0;
    slot->iosurf_seed = 0;
    slot->seed_check_frame = 0;
    slot->is_565 = 0;
}

static N31IosurfTex *find_iosurf_tex(uint32_t id) {
    if (!id) return NULL;
    uint32_t h = (id * 2654435761u) & (MAX_IOSURF_TEX - 1);
    for (int i = 0; i < MAX_IOSURF_TEX; i++) {
        N31IosurfTex *t = &gIosurfTex[(h + i) & (MAX_IOSURF_TEX - 1)];
        if (t->id == id) return t;
        if (t->id == 0) return NULL;
    }
    return NULL;
}

static N31IosurfTex *record_tex_meta(uint32_t id, uint32_t w, uint32_t h, uint32_t pot_w, uint32_t pot_h, uint8_t is_rect) {
    if (!id) return NULL;
    uint32_t idx = (id * 2654435761u) & (MAX_IOSURF_TEX - 1);
    N31IosurfTex *slot = NULL;
    for (int i = 0; i < MAX_IOSURF_TEX; i++) {
        N31IosurfTex *t = &gIosurfTex[(idx + i) & (MAX_IOSURF_TEX - 1)];
        if (t->id == id) { slot = t; break; }
        if (t->id == 0) { if (!slot) slot = t; break; }
        if (t->id == 0xFFFFFFFFu && !slot) slot = t;
    }
    if (!slot) return NULL;
    if (slot->id == id) release_iosurf_meta(slot);
    slot->id = id;
    slot->w = (float)(w ? w : 1);
    slot->h = (float)(h ? h : 1);
    slot->pot_w = (float)(pot_w ? pot_w : 1);
    slot->pot_h = (float)(pot_h ? pot_h : 1);
    slot->is_rect = is_rect;
    return slot;
}

static void record_iosurf_tex(uint32_t id, uint32_t w, uint32_t h, uint32_t pot_w, uint32_t pot_h) {
    (void)record_tex_meta(id, w, h, pot_w, pot_h, 1);
}

static void remove_iosurf_tex(uint32_t id) {
    N31IosurfTex *slot = find_iosurf_tex(id);
    if (slot) {
        release_iosurf_meta(slot);
        slot->id = 0xFFFFFFFFu;
    }
}

static inline N31GL2Ctx *find_ctx(void *hw_ctx) {
    if (gLastCtx && gLastCtx->hw_ctx == hw_ctx)
        return gLastCtx;
    for (int i = 0; i < MAX_CTXS; i++) {
        if (gCtxTable[i] && gCtxTable[i]->hw_ctx == hw_ctx) {
            gLastCtx = gCtxTable[i];
            return gLastCtx;
        }
    }
    return NULL;
}

static void init_program_defaults(N31Program *p) {
    memset(p, 0, sizeof(*p));
    p->used = 1;
    p->frag_mode = FRAG_COLOR;
    p->attr_pos = 0;
    p->attr_col = 1;
    p->attr_tc0 = 2;
    p->attr_tc1 = 3;
    p->attr_tc2 = 4;
    p->vertex_matrix[0] = p->vertex_matrix[5] = p->vertex_matrix[10] = p->vertex_matrix[15] = 1.0f;
    p->texmat0[0] = p->texmat0[1] = 1.0f;
    p->texmat1[0] = p->texmat1[1] = 1.0f;
    p->tex0_unit = 0;
    p->tex1_unit = 1;
    for (int k = 0; k < 3; k++)
        p->vm_part[k][0] = p->vm_part[k][5] = p->vm_part[k][10] = p->vm_part[k][15] = 1.0f;
}

static uint8_t parse_sample_mod(const char *src, const char *s_name) {
    char pat[48];
    snprintf(pat, sizeof(pat), "%s = vec4 (t%c.rgb, 1.)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_OPAQUE_RGB;
    snprintf(pat, sizeof(pat), "%s = vec4(t%c.rgb, 1.)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_OPAQUE_RGB;
    snprintf(pat, sizeof(pat), "%s = vec4 (t%c.rrr, 1.)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_OPAQUE_GRAY;
    snprintf(pat, sizeof(pat), "%s = vec4(t%c.rrr, 1.)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_OPAQUE_GRAY;
    snprintf(pat, sizeof(pat), "%s = vec4 (t%c.xxx, 1.)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_OPAQUE_GRAY;
    snprintf(pat, sizeof(pat), "%s = vec4(t%c.xxx, 1.)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_OPAQUE_GRAY;
    snprintf(pat, sizeof(pat), "%s = vec4 (0., 0., 0., t%c.a)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_ONLY;
    snprintf(pat, sizeof(pat), "%s = vec4(0., 0., 0., t%c.a)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_ONLY;
    snprintf(pat, sizeof(pat), "%s = vec4 (0., 0., 0., t%c.r)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_ONLY;
    snprintf(pat, sizeof(pat), "%s = vec4(0., 0., 0., t%c.r)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_ONLY;
    snprintf(pat, sizeof(pat), "%s = vec4 (t%c.a)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_SPLAT;
    snprintf(pat, sizeof(pat), "%s = vec4(t%c.a)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_SPLAT;
    snprintf(pat, sizeof(pat), "%s = vec4 (t%c.r)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_SPLAT;
    snprintf(pat, sizeof(pat), "%s = vec4(t%c.r)", s_name, s_name[1]);
    if (strstr(src, pat)) return SMOD_ALPHA_SPLAT;
    return SMOD_NORMAL;
}

static void parse_fragment_shader(N31Shader *sh, const char *src) {
    sh->has_t0 = (strstr(src, "texture0") != NULL || strstr(src, "image") != NULL);
    sh->has_t1 = (strstr(src, "texture1") != NULL);
    int app_tex = !sh->has_t0 && strstr(src, "texture2D") != NULL; /* app sampler name */
    if (app_tex) sh->has_t0 = 1;
    sh->s0_mod = parse_sample_mod(src, "s0");
    sh->s1_mod = parse_sample_mod(src, "s1");
    sh->blur_kind = BLUR_NONE;

    if (strstr(src, "s0 = vec4(0.)") || strstr(src, "s0 = vec4 (0.)")) {
        sh->frag_mode = FRAG_ZERO;
        sh->has_t0 = 0;
        sh->has_t1 = 0;
        return;
    }
    if (strstr(src, "1.0/8.0") && strstr(src, "offset[")) {
        sh->frag_mode = FRAG_BLUR;
        sh->blur_kind = BLUR_BOX8;
        sh->has_t0 = 1;
        sh->has_t1 = 0;
        return;
    }
    if (strstr(src, "weight")) {
        sh->frag_mode = FRAG_BLUR;
        sh->has_t0 = 1;
        sh->has_t1 = 0;
        if (strstr(src, "(q2 + q3) * weight.x") ||
            (strstr(src, "q6 * weight[0].x") && strstr(src, "q7 * weight[0].x"))) {
            sh->blur_kind = BLUR_SYM_EVEN;
        } else if (strstr(src, "q0 * weight.x") && strstr(src, "q1 * weight.y") &&
                   !strstr(src, "q4")) {
            sh->blur_kind = BLUR_ASYM4;
        } else {
            sh->blur_kind = BLUR_SYM_ODD;
        }
        return;
    }
    const char *out = strstr(src, "gl_FragData[0] = ");
    if (!out) out = strstr(src, "gl_FragColor = ");
    if (!out) {
        sh->frag_mode = sh->has_t0 ? FRAG_COLOR_MUL_S0 : FRAG_COLOR;
        return;
    }
    if (strstr(out, "color * s0 * (1.0 - s1.a)") || strstr(out, "color0 * s0 * (1.0 - s1.a)"))
        sh->frag_mode = FRAG_COLOR_MUL_S0_INV_S1A;
    else if (strstr(out, "color * s0 * s1.a") || strstr(out, "color0 * s0 * s1.a"))
        sh->frag_mode = FRAG_COLOR_MUL_S0_S1A;
    else if (strstr(out, "mix (s1, s0, color.a)") || strstr(out, "mix (s1, s0, color0.a)") ||
             strstr(out, "mix(s1, s0, color.a)") || strstr(out, "mix(s1, s0, color0.a)"))
        sh->frag_mode = FRAG_MIX_S1_S0_CA;
    else if (strstr(out, "mix (color, s0,") || strstr(out, "mix (color * s0.a, s0,") ||
             strstr(out, "mix (color0, s0,") || strstr(out, "mix (color0 * s0.a, s0,") ||
             strstr(out, "mix(color, s0,") || strstr(out, "mix(color * s0.a, s0,") ||
             strstr(out, "mix(color0, s0,") || strstr(out, "mix(color0 * s0.a, s0,"))
        sh->frag_mode = FRAG_MIX_COLOR_S0_FX;
    else if (strstr(out, "color * (1.0 - s0.a)") || strstr(out, "color0 * (1.0 - s0.a)"))
        sh->frag_mode = FRAG_COLOR_MUL_INV_S0A;
    else if (strstr(out, "color * s0.a") || strstr(out, "color0 * s0.a"))
        sh->frag_mode = FRAG_COLOR_MUL_S0A;
    else if (strstr(out, "color * s0") || strstr(out, "color0 * s0"))
        sh->frag_mode = FRAG_COLOR_MUL_S0;
    else if (strstr(out, "s0.rgb + color.rgb*s0.a") || strstr(out, "s0.rgb + color0.rgb*s0.a"))
        sh->frag_mode = FRAG_ADD_COLOR_S0A;
    else if (strstr(out, "s0.rgb - color.rgb*s0.a") || strstr(out, "s0.rgb - color0.rgb*s0.a"))
        sh->frag_mode = FRAG_SUB_COLOR_S0A;
    else if (strstr(out, "= s0;") || strstr(out, "colorMonochrome") ||
             strstr(out, "dot (s0.rgb") || strstr(out, "dot(s0.rgb"))
        sh->frag_mode = FRAG_S0;
    else if (strstr(out, "= color;") || strstr(out, "= color0;"))
        sh->frag_mode = FRAG_COLOR;
    else if (app_tex)
        /* app shader: "texture2D(...)" alone, or multiplied by a color */
        sh->frag_mode = strchr(out, '*') ? FRAG_COLOR_MUL_S0 : FRAG_S0;
    else
        sh->frag_mode = sh->has_t0 ? FRAG_COLOR_MUL_S0 : FRAG_COLOR;
}


/* ---- App shader declarations (non-QuartzCore naming) ---- */

static int is_ident_ch(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
/* next identifier/number token at or after *pp; returns its length (0 at end) */
static int next_tok(const char **pp, const char *end, const char **tok) {
    const char *q = *pp;
    while (q < end) {
        if (q + 1 < end && q[0] == '/' && q[1] == '/') { while (q < end && *q != '\n') q++; continue; }
        if (q + 1 < end && q[0] == '/' && q[1] == '*') {
            q += 2;
            while (q + 1 < end && !(q[0] == '*' && q[1] == '/')) q++;
            q += 2;
            continue;
        }
        if (is_ident_ch(*q)) break;
        if (*q == ';' || *q == ',' || *q == '=' || *q == '{' || *q == '}') { *tok = q; *pp = q + 1; return 1; }
        q++;
    }
    if (q >= end) { *pp = end; return 0; }
    const char *b = q;
    while (q < end && is_ident_ch(*q)) q++;
    *tok = b;
    *pp = q;
    return (int)(q - b);
}
static int tok_is(const char *t, int n, const char *w) {
    return (int)strlen(w) == n && memcmp(t, w, (size_t)n) == 0;
}
static uint32_t glsl_type(const char *t, int n) {
    static const struct { const char *s; uint32_t e; } tab[] = {
        { "float", 0x1406 }, { "vec2", 0x8B50 }, { "vec3", 0x8B51 }, { "vec4", 0x8B52 },
        { "int", 0x1404 }, { "ivec2", 0x8B53 }, { "ivec3", 0x8B54 }, { "ivec4", 0x8B55 },
        { "bool", 0x8B56 }, { "mat2", 0x8B5A }, { "mat3", 0x8B5B }, { "mat4", 0x8B5C },
        { "sampler2D", 0x8B5E }, { "samplerCube", 0x8B60 },
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
        if (tok_is(t, n, tab[i].s)) return tab[i].e;
    return 0;
}
static N31Decl *decl_find(N31Decls *ds, const char *name, int n) {
    for (int i = 0; i < ds->n; i++)
        if ((int)strlen(ds->d[i].name) == n && memcmp(ds->d[i].name, name, (size_t)n) == 0)
            return &ds->d[i];
    return NULL;
}
static void decl_add(N31Decls *ds, const char *name, int n, uint32_t type, uint8_t is_attr) {
    if (n <= 0 || n >= DECL_NAME_LEN || ds->n >= MAX_DECLS || decl_find(ds, name, n)) return;
    N31Decl *d = &ds->d[ds->n++];
    memcpy(d->name, name, (size_t)n);
    d->name[n] = '\0';
    d->type = type;
    d->is_attr = is_attr;
}
/* "attribute T a;" and "uniform [precision] T u, v[4];" */
static void parse_decls(N31Decls *ds, const char *src, uint32_t shader_type) {
    const char *q = src, *end = src + strlen(src), *t;
    int n;
    while ((n = next_tok(&q, end, &t)) > 0) {
        int is_attr = tok_is(t, n, "attribute");
        if (tok_is(t, n, "varying") && shader_type == GL_FRAGMENT_SHADER) {
            while ((n = next_tok(&q, end, &t)) > 0) {
                if (tok_is(t, n, "lowp") || tok_is(t, n, "mediump") || tok_is(t, n, "highp")) continue;
                if (tok_is(t, n, "vec4") || tok_is(t, n, "vec3")) ds->frag_vec4_varying = 1;
                break;
            }
            continue;
        }
        if (!is_attr && !tok_is(t, n, "uniform")) continue;
        uint32_t type = 0;
        while ((n = next_tok(&q, end, &t)) > 0) {
            if (tok_is(t, n, "lowp") || tok_is(t, n, "mediump") || tok_is(t, n, "highp")) continue;
            type = glsl_type(t, n);
            break;
        }
        if (!type) continue;
        while ((n = next_tok(&q, end, &t)) > 0 && *t != ';') {
            if (*t == ',' || (*t >= '0' && *t <= '9')) continue;
            decl_add(ds, t, n, type, (uint8_t)is_attr);
            if (type == 0x8B5E && !is_attr && shader_type == GL_FRAGMENT_SHADER && ds->nsamp < 2) {
                memcpy(ds->sampler[ds->nsamp], t, (size_t)n);
                ds->sampler[ds->nsamp][n] = '\0';
                ds->nsamp++;
            }
        }
    }
    /* expression assigned to gl_Position / gl_FragColor */
    const char *key = shader_type == GL_VERTEX_SHADER ? "gl_Position" : "gl_FragColor";
    const char *e = strstr(src, key);
    if (!e && shader_type == GL_FRAGMENT_SHADER) e = strstr(src, "gl_FragData[0]");
    if (!e) return;
    e = strchr(e, '=');
    if (!e) return;
    const char *stop = strchr(e, ';');
    if (!stop) stop = end;
    q = e + 1;
    while ((n = next_tok(&q, stop, &t)) > 0) {
        N31Decl *d = decl_find(ds, t, n);
        if (!d || d->is_attr) continue;
        if (shader_type == GL_VERTEX_SHADER && d->type == 0x8B5C && ds->npos < 3) {
            memcpy(ds->pos_mat[ds->npos++], d->name, DECL_NAME_LEN);
        } else if (shader_type == GL_FRAGMENT_SHADER && d->type == 0x8B52 && !ds->ucolor[0] &&
                   strcmp(d->name, "function_arg") != 0 && strncmp(d->name, "texmat", 6) != 0 &&
                   strncmp(d->name, "weight", 6) != 0 && strncmp(d->name, "offset", 6) != 0) {
            memcpy(ds->ucolor, d->name, DECL_NAME_LEN);
        }
    }
}
static void merge_decls(N31Decls *dst, const N31Decls *src, uint32_t shader_type) {
    for (int i = 0; i < src->n; i++)
        decl_add(dst, src->d[i].name, (int)strlen(src->d[i].name), src->d[i].type, src->d[i].is_attr);
    if (shader_type == GL_VERTEX_SHADER) {
        dst->npos = src->npos;
        memcpy(dst->pos_mat, src->pos_mat, sizeof(dst->pos_mat));
    } else {
        memcpy(dst->ucolor, src->ucolor, sizeof(dst->ucolor));
        memcpy(dst->sampler, src->sampler, sizeof(dst->sampler));
        dst->nsamp = src->nsamp;
        dst->frag_vec4_varying = src->frag_vec4_varying;
    }
}
/* attribute role from an app's name: 0 position, 1 color, 2 texcoord0, 3 texcoord1, -1 other */
static int attr_role(const char *name) {
    char lc[DECL_NAME_LEN];
    size_t i;
    for (i = 0; name[i] && i + 1 < sizeof(lc); i++)
        lc[i] = (name[i] >= 'A' && name[i] <= 'Z') ? (char)(name[i] + 32) : name[i];
    lc[i] = '\0';
    if (strstr(lc, "normal") || strstr(lc, "tangent") || strstr(lc, "weight") || strstr(lc, "index"))
        return -1;
    if (strstr(lc, "texcoord") || strstr(lc, "tex_coord") || strstr(lc, "uv") ||
        (strstr(lc, "tex") && strstr(lc, "coord")))
        return (i > 0 && lc[i - 1] == '1') ? 3 : 2;
    if (strstr(lc, "color") || strstr(lc, "colour") || strstr(lc, "col"))
        return 1;
    if (strstr(lc, "pos") || strstr(lc, "vert"))
        return 0;
    return -1;
}
static int is_mvp_name(const char *name) {
    char lc[DECL_NAME_LEN];
    size_t i;
    for (i = 0; name[i] && i + 1 < sizeof(lc); i++)
        lc[i] = (name[i] >= 'A' && name[i] <= 'Z') ? (char)(name[i] + 32) : name[i];
    lc[i] = '\0';
    return strstr(lc, "mvp") || strstr(lc, "modelviewprojection");
}
static void mat4_mul(float *o, const float *a, const float *b) {
    float r[16];
    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++)
            r[c * 4 + rr] = a[rr] * b[c * 4] + a[4 + rr] * b[c * 4 + 1] +
                            a[8 + rr] * b[c * 4 + 2] + a[12 + rr] * b[c * 4 + 3];
    memcpy(o, r, 64);
}

static void gli_klog(const char *msg);

/* ---- Shader & Program API ---- */

static uint32_t gl2_create_shader(void *ctx, uint32_t type) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return 0;
    for (int i = 1; i < MAX_SHADERS; i++) {
        if (!st->shaders[i].used) {
            memset(&st->shaders[i], 0, sizeof(st->shaders[i]));
            st->shaders[i].used = 1;
            st->shaders[i].type = type;
            return (uint32_t)i;
        }
    }
    return 0;
}

static void gl2_shader_source(void *ctx, uint32_t shader, int count,
                              const char *const *strings, const int *lengths) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || shader == 0 || shader >= MAX_SHADERS || !st->shaders[shader].used) return;

    char buf[4096];
    size_t pos = 0;
    for (int i = 0; i < count && pos + 1 < sizeof(buf); i++) {
        const char *s = strings ? strings[i] : NULL;
        if (!s) continue;
        size_t len = (lengths && lengths[i] >= 0) ? (size_t)lengths[i] : strlen(s);
        if (pos + len >= sizeof(buf)) len = sizeof(buf) - 1 - pos;
        memcpy(buf + pos, s, len);
        pos += len;
    }
    buf[pos] = '\0';
    memset(&st->shaders[shader].decls, 0, sizeof(st->shaders[shader].decls));
    parse_decls(&st->shaders[shader].decls, buf, st->shaders[shader].type);
    if (st->shaders[shader].type == GL_FRAGMENT_SHADER)
        parse_fragment_shader(&st->shaders[shader], buf);
}

static void gl2_compile_shader(void *ctx, uint32_t shader) {
    (void)ctx; (void)shader;
}

static uint32_t gl2_create_program(void *ctx) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return 0;
    for (int i = 1; i < MAX_PROGRAMS; i++) {
        if (!st->programs[i].used) {
            init_program_defaults(&st->programs[i]);
            return (uint32_t)(MAX_SHADERS + i);
        }
    }
    return 0;
}

static inline N31Program *get_prog(N31GL2Ctx *st, uint32_t prog) {
    if (!st || prog <= MAX_SHADERS || prog >= MAX_SHADERS + MAX_PROGRAMS) return NULL;
    N31Program *p = &st->programs[prog - MAX_SHADERS];
    return p->used ? p : NULL;
}

static void gl2_attach_shader(void *ctx, uint32_t prog, uint32_t shader) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, prog);
    if (!p || shader == 0 || shader >= MAX_SHADERS || !st->shaders[shader].used) return;
    N31Shader *sh = &st->shaders[shader];
    merge_decls(&p->decls, &sh->decls, sh->type);
    if (sh->type == GL_FRAGMENT_SHADER) {
        p->frag_mode = sh->frag_mode;
        p->blur_kind = sh->blur_kind;
        p->s0_mod = sh->s0_mod;
        p->s1_mod = sh->s1_mod;
        p->has_t0 = sh->has_t0;
        p->has_t1 = sh->has_t1;
    }
}

static void gl2_bind_attrib_location(void *ctx, uint32_t prog, uint32_t idx, const char *name) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, prog);
    if (!p || !name || idx >= MAX_ATTRIBS) return;
    if (strcmp(name, "vertex_position") == 0 || strstr(name, "pos") || strstr(name, "Pos"))
        p->attr_pos = (int8_t)idx;
    else if (strcmp(name, "vertex_color1") == 0)
        return; /* Do not let secondary vertex_color1 clobber primary vertex_color0 */
    else if (strcmp(name, "vertex_color") == 0 || strcmp(name, "vertex_color0") == 0 ||
             strstr(name, "col") || strstr(name, "Col"))
        p->attr_col = (int8_t)idx;
    else if (strcmp(name, "vertex_texcoord0") == 0 || strstr(name, "texcoord0") || strstr(name, "TexCoord0"))
        p->attr_tc0 = (int8_t)idx;
    else if (strcmp(name, "vertex_texcoord1") == 0 || strstr(name, "texcoord1") || strstr(name, "TexCoord1"))
        p->attr_tc1 = (int8_t)idx;
    else if (strcmp(name, "vertex_texcoord2") == 0)
        p->attr_tc2 = (int8_t)idx;
    else if (attr_role(name) == 2)
        p->attr_tc0 = (int8_t)idx;
    else if (attr_role(name) == 3)
        p->attr_tc1 = (int8_t)idx;
}

static int gl2_get_attrib_location(void *ctx, uint32_t prog, const char *name) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, prog);
    if (!p || !name) return -1;
    if (strcmp(name, "vertex_position") == 0) return p->attr_pos;
    if (strcmp(name, "vertex_color") == 0 || strcmp(name, "vertex_color0") == 0) return p->attr_col;
    if (strcmp(name, "vertex_texcoord0") == 0) return p->attr_tc0;
    if (strcmp(name, "vertex_texcoord1") == 0) return p->attr_tc1;
    if (strcmp(name, "vertex_texcoord2") == 0) return p->attr_tc2;
    /* app names: by role, or a spare index for attributes the MBX cannot use */
    switch (attr_role(name)) {
    case 0: return p->attr_pos;
    case 1: return p->attr_col;
    case 2: return p->attr_tc0;
    case 3: return p->attr_tc1;
    default: break;
    }
    int spare = 5;
    for (int i = 0; i < p->decls.n; i++) {
        if (!p->decls.d[i].is_attr || attr_role(p->decls.d[i].name) >= 0) continue;
        if (strcmp(p->decls.d[i].name, name) == 0) return spare < MAX_ATTRIBS ? spare : -1;
        spare++;
    }
    return -1;
}

static void gl2_link_program(void *ctx, uint32_t prog) {
    (void)ctx; (void)prog;
}

static void gl2_use_program(void *ctx, uint32_t prog) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    st->current_prog = prog;
    st->state_dirty = 1;
}

static void gl2_delete_object(void *ctx, uint32_t obj) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || obj == 0) return;
    if (obj < MAX_SHADERS) {
        st->shaders[obj].used = 0;
    } else if (obj < MAX_SHADERS + MAX_PROGRAMS) {
        st->programs[obj - MAX_SHADERS].used = 0;
        if (st->current_prog == obj) st->current_prog = 0;
    }
}

static void gl2_get_shaderiv(void *ctx, uint32_t shader, uint32_t pname, int *params) {
    (void)ctx; (void)shader;
    if (!params) return;
    if (pname == GL_COMPILE_STATUS) *params = GL_TRUE;
    else if (pname == GL_INFO_LOG_LENGTH) *params = 0;
    else *params = 0;
}

static void gl2_get_programiv(void *ctx, uint32_t prog, uint32_t pname, int *params) {
    if (!params) return;
    if (pname == GL_ACTIVE_ATTRIBUTES || pname == GL_ACTIVE_UNIFORMS ||
        pname == GL_ACTIVE_ATTRIBUTE_MAX_LENGTH || pname == GL_ACTIVE_UNIFORM_MAX_LENGTH) {
        N31Program *p = get_prog(find_ctx(ctx), prog);
        int want_attr = (pname == GL_ACTIVE_ATTRIBUTES || pname == GL_ACTIVE_ATTRIBUTE_MAX_LENGTH);
        int count = 0, maxlen = 0;
        for (int i = 0; p && i < p->decls.n; i++) {
            if (p->decls.d[i].is_attr != want_attr) continue;
            int l = (int)strlen(p->decls.d[i].name) + 1;
            count++;
            if (l > maxlen) maxlen = l;
        }
        *params = (pname == GL_ACTIVE_ATTRIBUTES || pname == GL_ACTIVE_UNIFORMS) ? count : maxlen;
        return;
    }
    if (pname == GL_LINK_STATUS) *params = GL_TRUE;
    else if (pname == GL_INFO_LOG_LENGTH) *params = 0;
    else *params = 0;
}

static void get_active(void *ctx, uint32_t prog, uint32_t index, int want_attr, int bufsize,
                       int *length, int *size, uint32_t *type, char *name) {
    N31Program *p = get_prog(find_ctx(ctx), prog);
    if (length) *length = 0;
    if (name && bufsize > 0) name[0] = '\0';
    for (int i = 0, k = 0; p && i < p->decls.n; i++) {
        if (p->decls.d[i].is_attr != want_attr) continue;
        if ((uint32_t)k++ != index) continue;
        int l = (int)strlen(p->decls.d[i].name);
        if (name && bufsize > 0) {
            if (l > bufsize - 1) l = bufsize - 1;
            memcpy(name, p->decls.d[i].name, (size_t)l);
            name[l] = '\0';
            if (length) *length = l;
        }
        if (size) *size = 1;
        if (type) *type = p->decls.d[i].type;
        return;
    }
}
static void gl2_get_active_attrib(void *ctx, uint32_t prog, uint32_t index, int bufsize,
                                  int *length, int *size, uint32_t *type, char *name) {
    get_active(ctx, prog, index, 1, bufsize, length, size, type, name);
}
static void gl2_get_active_uniform(void *ctx, uint32_t prog, uint32_t index, int bufsize,
                                   int *length, int *size, uint32_t *type, char *name) {
    get_active(ctx, prog, index, 0, bufsize, length, size, type, name);
}

static void gl2_get_info_log(void *ctx, uint32_t obj, int maxLen, int *len, char *log) {
    (void)ctx; (void)obj;
    if (len) *len = 0;
    if (log && maxLen > 0) log[0] = '\0';
}

static int gl2_get_uniform_location(void *ctx, uint32_t prog, const char *name) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, prog);
    if (!p || !name) return -1;
    if (strcmp(name, "vertex_matrix") == 0) return ULOC_VERTEX_MATRIX;
    if (strcmp(name, "texmat0") == 0) return ULOC_TEXMAT0;
    if (strcmp(name, "texmat1") == 0) return ULOC_TEXMAT1;
    if (strcmp(name, "texmat2") == 0) return ULOC_TEXMAT2;
    if (strcmp(name, "texture0") == 0 || strcmp(name, "image") == 0) return p->has_t0 ? ULOC_TEXTURE0 : -1;
    if (strcmp(name, "texture1") == 0) return p->has_t1 ? ULOC_TEXTURE1 : -1;
    if (strcmp(name, "texture2") == 0) return -1;
    if (strcmp(name, "function_arg") == 0) return ULOC_FUNCTION_ARG;
    if (strcmp(name, "offset") == 0 || strcmp(name, "offset[0]") == 0 || strcmp(name, "offset0") == 0) return ULOC_OFFSET0;
    if (strcmp(name, "offset[1]") == 0 || strcmp(name, "offset1") == 0) return ULOC_OFFSET1;
    if (strcmp(name, "offset[2]") == 0 || strcmp(name, "offset2") == 0) return ULOC_OFFSET2;
    if (strcmp(name, "offset[3]") == 0 || strcmp(name, "offset3") == 0) return ULOC_OFFSET3;
    if (strcmp(name, "offset[4]") == 0) return ULOC_OFFSET4;
    if (strcmp(name, "offset[5]") == 0) return ULOC_OFFSET5;
    if (strcmp(name, "offset[6]") == 0) return ULOC_OFFSET6;
    if (strcmp(name, "offset[7]") == 0) return ULOC_OFFSET7;
    if (strcmp(name, "weight") == 0 || strcmp(name, "weight[0]") == 0) return ULOC_WEIGHT0;
    if (strcmp(name, "weight[1]") == 0) return ULOC_WEIGHT1;
    /* app names */
    const N31Decls *ds = &p->decls;
    for (int k = 0; k < ds->npos; k++)
        if (strcmp(name, ds->pos_mat[k]) == 0)
            return ds->npos == 1 ? ULOC_VERTEX_MATRIX : ULOC_VMAT_PART0 + k;
    if (ds->npos == 0 && is_mvp_name(name)) return ULOC_VERTEX_MATRIX;
    if (ds->nsamp > 0 && strcmp(name, ds->sampler[0]) == 0) return p->has_t0 ? ULOC_TEXTURE0 : -1;
    if (ds->nsamp > 1 && strcmp(name, ds->sampler[1]) == 0) return p->has_t1 ? ULOC_TEXTURE1 : ULOC_UNKNOWN;
    if (ds->ucolor[0] && strcmp(name, ds->ucolor) == 0) return ULOC_UCOLOR;
    return ULOC_UNKNOWN;
}

/* ---- Uniforms ---- */

static void gl2_uniform1i(void *ctx, int loc, int v0) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p) return;
    if (loc == ULOC_TEXTURE0) { p->tex0_unit = v0; st->state_dirty = 1; }
    else if (loc == ULOC_TEXTURE1) { p->tex1_unit = v0; st->state_dirty = 1; }
}

static void gl2_uniform1f(void *ctx, int loc, float v0) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p) return;
    if (loc == ULOC_FUNCTION_ARG) { p->func_arg[0] = v0; st->state_dirty = 1; }
    else if (loc == ULOC_WEIGHT0) { p->blur_weights[0] = v0; p->blur_num_weights = 1; }
}

static void gl2_uniform2f(void *ctx, int loc, float v0, float v1) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p) return;
    if (loc >= ULOC_OFFSET0 && loc <= ULOC_OFFSET7) {
        int idx = loc - ULOC_OFFSET0;
        p->blur_offsets[idx][0] = v0;
        p->blur_offsets[idx][1] = v1;
        if ((uint8_t)(idx + 1) > p->blur_num_offsets)
            p->blur_num_offsets = (uint8_t)(idx + 1);
    }
}

static void gl2_uniform3f(void *ctx, int loc, float v0, float v1, float v2) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p) return;
    if (loc == ULOC_WEIGHT0) {
        p->blur_weights[0] = v0;
        p->blur_weights[1] = v1;
        p->blur_weights[2] = v2;
        p->blur_num_weights = 3;
    }
}

static void gl2_uniform4f(void *ctx, int loc, float v0, float v1, float v2, float v3) {
    float v[4] = { v0, v1, v2, v3 };
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p) return;
    if (loc == ULOC_UCOLOR) {
        memcpy(p->ucolor, v, 16);
        p->has_ucolor = 1;
        st->state_dirty = 1;
    } else if (loc == ULOC_TEXMAT0) {
        memcpy(p->texmat0, v, 16);
        p->has_tm0 = 1;
        st->state_dirty = 1;
    } else if (loc == ULOC_TEXMAT1) {
        memcpy(p->texmat1, v, 16);
        p->has_tm1 = 1;
        st->state_dirty = 1;
    } else if (loc == ULOC_FUNCTION_ARG) {
        memcpy(p->func_arg, v, 16);
        st->state_dirty = 1;
    } else if (loc == ULOC_WEIGHT0 || loc == ULOC_WEIGHT1) {
        int base = (loc == ULOC_WEIGHT1) ? 4 : 0;
        p->blur_weights[base + 0] = v0;
        p->blur_weights[base + 1] = v1;
        p->blur_weights[base + 2] = v2;
        p->blur_weights[base + 3] = v3;
        if ((uint8_t)(base + 4) > p->blur_num_weights)
            p->blur_num_weights = (uint8_t)(base + 4);
    }
}

static void gl2_uniform1iv(void *ctx, int loc, int count, const int *v) {
    if (!v || count <= 0) return;
    gl2_uniform1i(ctx, loc, v[0]);
}

static void gl2_uniform_matrix3fv(void *ctx, int loc, int count, uint8_t transpose, const float *v) {
    (void)ctx; (void)loc; (void)count; (void)transpose; (void)v;
}

static void gl2_uniform1fv(void *ctx, int loc, int count, const float *v) {
    if (!v || count <= 0) return;
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (p && (loc == ULOC_WEIGHT0 || loc == ULOC_WEIGHT1)) {
        int base = (loc == ULOC_WEIGHT1) ? 4 : 0;
        int n = count;
        if (base + n > 8) n = 8 - base;
        for (int i = 0; i < n; i++) p->blur_weights[base + i] = v[i];
        p->blur_num_weights = (uint8_t)(base + n);
        return;
    }
    gl2_uniform1f(ctx, loc, v[0]);
}

static void gl2_uniform2fv(void *ctx, int loc, int count, const float *v) {
    if (!v || count <= 0) return;
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p) return;
    if (loc >= ULOC_OFFSET0 && loc <= ULOC_OFFSET7) {
        int base = loc - ULOC_OFFSET0;
        int n = count;
        if (base + n > 8) n = 8 - base;
        for (int i = 0; i < n; i++) {
            p->blur_offsets[base + i][0] = v[i * 2 + 0];
            p->blur_offsets[base + i][1] = v[i * 2 + 1];
        }
        p->blur_num_offsets = (uint8_t)(base + n);
    }
}

static void gl2_uniform3fv(void *ctx, int loc, int count, const float *v) {
    if (!v || count <= 0) return;
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (p && loc == ULOC_WEIGHT0) {
        p->blur_weights[0] = v[0];
        p->blur_weights[1] = v[1];
        p->blur_weights[2] = v[2];
        p->blur_num_weights = 3;
    }
}

static void gl2_uniform4fv(void *ctx, int loc, int count, const float *v) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p || !v || count <= 0) return;
    if (loc == ULOC_UCOLOR) {
        memcpy(p->ucolor, v, 16);
        p->has_ucolor = 1;
        st->state_dirty = 1;
    } else if (loc == ULOC_TEXMAT0) {
        memcpy(p->texmat0, v, 16);
        p->has_tm0 = 1;
        st->state_dirty = 1;
    } else if (loc == ULOC_TEXMAT1) {
        memcpy(p->texmat1, v, 16);
        p->has_tm1 = 1;
        st->state_dirty = 1;
    } else if (loc == ULOC_FUNCTION_ARG) {
        memcpy(p->func_arg, v, 16);
        st->state_dirty = 1;
    } else if (loc == ULOC_WEIGHT0 || loc == ULOC_WEIGHT1) {
        int base = (loc == ULOC_WEIGHT1) ? 4 : 0;
        int n = count * 4;
        if (base + n > 8) n = 8 - base;
        for (int i = 0; i < n; i++) p->blur_weights[base + i] = v[i];
        p->blur_num_weights = (uint8_t)(base + n);
    }
}

static void gl2_uniform_matrix4fv(void *ctx, int loc, int count, uint8_t transpose, const float *v) {
    N31GL2Ctx *st = find_ctx(ctx);
    N31Program *p = get_prog(st, st ? st->current_prog : 0);
    if (!p || !v || count <= 0) return;
    if (loc == ULOC_VERTEX_MATRIX) {
        if (!transpose) {
            memcpy(p->vertex_matrix, v, 64);
        } else {
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++)
                    p->vertex_matrix[c * 4 + r] = v[r * 4 + c];
        }
        p->has_vmat = 1;
        st->state_dirty = 1;
    } else if (loc >= ULOC_VMAT_PART0 && loc <= ULOC_VMAT_PART2) {
        float *m = p->vm_part[loc - ULOC_VMAT_PART0];
        if (!transpose) {
            memcpy(m, v, 64);
        } else {
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++)
                    m[c * 4 + r] = v[r * 4 + c];
        }
        memcpy(p->vertex_matrix, p->vm_part[0], 64);
        for (int k = 1; k < p->decls.npos && k < 3; k++)
            mat4_mul(p->vertex_matrix, p->vertex_matrix, p->vm_part[k]);
        p->has_vmat = 1;
        st->state_dirty = 1;
    }
}

/* ---- Vertex Attributes ---- */

static void gl2_enable_vaa(void *ctx, uint32_t idx) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || idx >= MAX_ATTRIBS) return;
    ctx_attribs(st)[idx].enabled = 1;
    st->state_dirty = 1;
}

static void gl2_disable_vaa(void *ctx, uint32_t idx) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || idx >= MAX_ATTRIBS) return;
    ctx_attribs(st)[idx].enabled = 0;
    st->state_dirty = 1;
}

static void gl2_vertex_attrib_ptr(void *ctx, uint32_t idx, int size, uint32_t type,
                                  uint8_t normalized, int stride, const void *ptr) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || idx >= MAX_ATTRIBS) return;
    N31Attrib *a = &ctx_attribs(st)[idx];
    a->size = size;
    a->type = type;
    a->normalized = normalized;
    a->stride = stride;
    a->ptr = ptr;
    a->vbo = st->array_buf;
    st->state_dirty = 1;
}

static void gl2_bind_buffer(void *ctx, uint32_t target, uint32_t buffer) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (target == GL_ARRAY_BUFFER)
        st->array_buf = buffer;
    else if (target == GL_ELEMENT_ARRAY_BUFFER) {
        st->elem_buf = buffer;
        if (st->bound_vao) {
            for (int i = 0; i < 32; i++) {
                if (st->vaos[i].id == st->bound_vao) { st->vaos[i].elem_buf = buffer; break; }
            }
        }
    }
    if (st->hw_bind_buf)
        st->hw_bind_buf(ctx, target, buffer);
}

static void gl2_delete_buffers(void *ctx, int n, const uint32_t *buffers) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (buffers && n > 0) {
        for (int i = 0; i < n; i++) {
            N31VboMeta *m = vbo_find(buffers[i], 0);
            if (m) {
                if (m->map_ptr) free(m->map_ptr);
                memset(m, 0, sizeof(*m));
                m->id = 0xFFFFFFFFu;
            }
            if (st && st->array_buf == buffers[i]) st->array_buf = 0;
            if (st && st->elem_buf == buffers[i]) st->elem_buf = 0;
        }
    }
    if (st && st->hw_del_bufs)
        st->hw_del_bufs(ctx, n, buffers);
}

static void gl2_buffer_data(void *ctx, uint32_t target, intptr_t size, const void *data, uint32_t usage) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_buffer_data) return;
    /* GLES 1.1 MBXGLEngine_hw only accepts GL_STATIC_DRAW (0x88E4) and GL_DYNAMIC_DRAW (0x88E8).
     * Remap GLES 2/3 GL_STREAM_DRAW (0x88E0) and other hints to GL_DYNAMIC_DRAW so VBOs allocate! */
    if (usage != 0x88E4u && usage != 0x88E8u)
        usage = 0x88E8u;
    uint32_t bid = (target == GL_ARRAY_BUFFER) ? st->array_buf :
                   (target == GL_ELEMENT_ARRAY_BUFFER) ? st->elem_buf : 0u;
    if (bid) {
        N31VboMeta *m = vbo_find(bid, 1);
        if (m) {
            if (m->map_ptr) { free(m->map_ptr); m->map_ptr = NULL; }
            m->size = (size > 0) ? size : 0;
            m->head_len = 0;
            m->slice_off = 0;
            m->slice_len = 0;
            if (data && size > 0)
                vbo_shadow_write(m, 0, size, data);
        }
    }
    st->hw_buffer_data(ctx, target, size, data, usage);
}

static void gl2_buffer_sub_data(void *ctx, uint32_t target, intptr_t offset, intptr_t size, const void *data) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_buffer_sub_data) return;
    uint32_t bid = (target == GL_ARRAY_BUFFER) ? st->array_buf :
                   (target == GL_ELEMENT_ARRAY_BUFFER) ? st->elem_buf : 0u;
    if (bid && data && size > 0 && offset >= 0) {
        N31VboMeta *m = vbo_find(bid, 0);
        if (m)
            vbo_shadow_write(m, offset, size, data);
    }
    st->hw_buffer_sub_data(ctx, target, offset, size, data);
}

static void *gl2_map_buffer_range(void *ctx, uint32_t target, intptr_t offset, intptr_t length, uint32_t access) {
    (void)access;
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || length <= 0 || offset < 0) return NULL;
    uint32_t bid = (target == GL_ARRAY_BUFFER) ? st->array_buf :
                   (target == GL_ELEMENT_ARRAY_BUFFER) ? st->elem_buf : 0u;
    if (!bid) return NULL;
    N31VboMeta *m = vbo_find(bid, 1);
    if (!m) return NULL;
    if (m->map_ptr) { free(m->map_ptr); m->map_ptr = NULL; }
    m->map_ptr = calloc(1, (size_t)length);
    if (!m->map_ptr) return NULL;
    m->map_off = offset;
    m->map_len = length;
    return m->map_ptr;
}

static uint8_t gl2_unmap_buffer(void *ctx, uint32_t target) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return 0;
    uint32_t bid = (target == GL_ARRAY_BUFFER) ? st->array_buf :
                   (target == GL_ELEMENT_ARRAY_BUFFER) ? st->elem_buf : 0u;
    if (bid) {
        N31VboMeta *m = vbo_find(bid, 0);
        if (m && m->map_ptr) {
            vbo_shadow_write(m, m->map_off, m->map_len, m->map_ptr);
            if (st->hw_buffer_sub_data)
                st->hw_buffer_sub_data(ctx, target, m->map_off, m->map_len, m->map_ptr);
            free(m->map_ptr);
            m->map_ptr = NULL;
            m->map_off = 0;
            m->map_len = 0;
            return 1;
        }
    }
    if (st->hw_unmap_buf)
        return st->hw_unmap_buf(ctx, target);
    return 1;
}

static void gl2_gen_vaos(void *ctx, int n, uint32_t *arrays) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !arrays || n <= 0) return;
    if (!st->next_vao_id) st->next_vao_id = 1;
    for (int i = 0; i < n; i++) {
        uint32_t id = st->next_vao_id++;
        arrays[i] = id;
        for (int j = 0; j < 32; j++) {
            if (!st->vaos[j].id) {
                memset(&st->vaos[j], 0, sizeof(st->vaos[j]));
                st->vaos[j].id = id;
                for (int k = 0; k < MAX_ATTRIBS; k++) {
                    st->vaos[j].attribs[k].const_val[0] = 1.0f;
                    st->vaos[j].attribs[k].const_val[1] = 1.0f;
                    st->vaos[j].attribs[k].const_val[2] = 1.0f;
                    st->vaos[j].attribs[k].const_val[3] = 1.0f;
                }
                break;
            }
        }
    }
}

static void gl2_delete_vaos(void *ctx, int n, const uint32_t *arrays) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !arrays || n <= 0) return;
    for (int i = 0; i < n; i++) {
        uint32_t id = arrays[i];
        if (!id) continue;
        if (st->bound_vao == id) st->bound_vao = 0;
        for (int j = 0; j < 32; j++) {
            if (st->vaos[j].id == id) { memset(&st->vaos[j], 0, sizeof(st->vaos[j])); break; }
        }
    }
}

static void gl2_bind_vao(void *ctx, uint32_t array) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    st->bound_vao = array;
    uint32_t eb = 0;
    if (array) {
        int found = 0;
        for (int j = 0; j < 32; j++) {
            if (st->vaos[j].id == array) { eb = st->vaos[j].elem_buf; found = 1; break; }
        }
        if (!found) {
            for (int j = 0; j < 32; j++) {
                if (!st->vaos[j].id) {
                    memset(&st->vaos[j], 0, sizeof(st->vaos[j]));
                    st->vaos[j].id = array;
                    for (int k = 0; k < MAX_ATTRIBS; k++) {
                        st->vaos[j].attribs[k].const_val[0] = 1.0f;
                        st->vaos[j].attribs[k].const_val[1] = 1.0f;
                        st->vaos[j].attribs[k].const_val[2] = 1.0f;
                        st->vaos[j].attribs[k].const_val[3] = 1.0f;
                    }
                    break;
                }
            }
        }
    }
    st->elem_buf = eb;
    if (st->hw_bind_buf)
        st->hw_bind_buf(ctx, GL_ELEMENT_ARRAY_BUFFER, eb);
    st->state_dirty = 1;
}

static void gl2_vertex_attrib_4f(void *ctx, uint32_t idx, float x, float y, float z, float w) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || idx >= MAX_ATTRIBS) return;
    N31Attrib *a = &ctx_attribs(st)[idx];
    a->const_val[0] = x;
    a->const_val[1] = y;
    a->const_val[2] = z;
    a->const_val[3] = w;
    st->state_dirty = 1;
}

static void gl2_vertex_attrib_4fv(void *ctx, uint32_t idx, const float *v) {
    if (!v) return;
    gl2_vertex_attrib_4f(ctx, idx, v[0], v[1], v[2], v[3]);
}

static void gl2_active_texture(void *ctx, uint32_t tex) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    st->client_active_tex = tex;
    if (tex >= GL_TEXTURE0 && tex < GL_TEXTURE0 + 2) {
        if (st->cached_active_tex != tex) {
            st->hw_active_tex(ctx, tex);
            st->cached_active_tex = tex;
        }
    }
}

static void gl2_bind_texture(void *ctx, uint32_t target, uint32_t tex) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (st->client_active_tex >= GL_TEXTURE0 + 2) return;
    uint32_t unit = *(const uint32_t *)((const uint8_t *)ctx + 0x364);
    if (target == GL_TEXTURE_2D && unit < 2) {
        N31IosurfTex *rt = tex ? find_iosurf_tex(tex) : NULL;
        uint8_t want_rect = (rt && rt->is_rect) ? 1u : 0u;
        if (st->unit_tex_id[unit] == tex && st->unit_is_rect[unit] == want_rect)
            return;
        st->unit_tex_id[unit] = tex;
        if (want_rect) {
            st->unit_is_rect[unit] = 1;
            st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, tex);
            return;
        }
        if (tex == 0 && st->unit_is_rect[unit]) {
            st->unit_is_rect[unit] = 0;
            st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, 0);
        } else {
            st->unit_is_rect[unit] = 0;
        }
    }
    st->hw_bind_tex(ctx, target, tex);
}

static void gl2_delete_textures(void *ctx, int n, const uint32_t *textures) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (textures && n > 0) {
        for (int i = 0; i < n; i++) {
            uint32_t id = textures[i];
            remove_iosurf_tex(id);
            if (st->unit_tex_id[0] == id) { st->unit_tex_id[0] = 0; st->unit_is_rect[0] = 0; }
            if (st->unit_tex_id[1] == id) { st->unit_tex_id[1] = 0; st->unit_is_rect[1] = 0; }
        }
    }
    if (st->hw_del_tex)
        st->hw_del_tex(ctx, n, textures);
}

static inline uint32_t remap_tex_target(N31GL2Ctx *st, void *ctx, uint32_t target) {
    if (target == GL_TEXTURE_2D) {
        uint32_t unit = *(const uint32_t *)((const uint8_t *)ctx + 0x364);
        if (unit < 2 && st->unit_is_rect[unit])
            return GL_TEXTURE_RECTANGLE_EXT;
    }
    return target;
}

static void gl2_tex_parami(void *ctx, uint32_t target, uint32_t pname, int param) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_tex_parami || st->client_active_tex >= GL_TEXTURE0 + 2) return;
    st->hw_tex_parami(ctx, remap_tex_target(st, ctx, target), pname, param);
}

static void gl2_tex_paramf(void *ctx, uint32_t target, uint32_t pname, float param) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_tex_paramf || st->client_active_tex >= GL_TEXTURE0 + 2) return;
    st->hw_tex_paramf(ctx, remap_tex_target(st, ctx, target), pname, param);
}

static void gl2_tex_paramiv(void *ctx, uint32_t target, uint32_t pname, const int *params) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_tex_paramiv || st->client_active_tex >= GL_TEXTURE0 + 2) return;
    st->hw_tex_paramiv(ctx, remap_tex_target(st, ctx, target), pname, params);
}

static void gl2_tex_paramfv(void *ctx, uint32_t target, uint32_t pname, const float *params) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_tex_paramfv || st->client_active_tex >= GL_TEXTURE0 + 2) return;
    st->hw_tex_paramfv(ctx, remap_tex_target(st, ctx, target), pname, params);
}

static uint32_t gl_pixel_bytes(uint32_t format, uint32_t type) {
    if (type == 0x8363 || type == 0x8033 || type == 0x8034) return 2;
    switch (format) {
    case 0x1906: /* GL_ALPHA */
    case 0x1909: /* GL_LUMINANCE */
    case 0x1903: /* GL_RED_EXT */
        return 1;
    case 0x190A: /* GL_LUMINANCE_ALPHA */
    case 0x8227: /* GL_RG_EXT */
        return 2;
    case 0x1907: /* GL_RGB */
        return 3;
    default:     /* GL_RGBA / GL_BGRA_EXT */
        return 4;
    }
}

static inline uint32_t next_pow2(uint32_t v) {
    if (v <= 1u) return 1u;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1u;
}

static void gl2_pixel_storei(void *ctx, uint32_t pname, int param) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (pname == 0x0CF2) { /* GL_UNPACK_ROW_LENGTH_EXT */
        st->unpack_row_length = param;
        return;
    }
    if (pname == 0x8A16) { /* GL_UNPACK_ROW_BYTES_APPLE */
        st->unpack_row_bytes = param;
        return;
    }
    if (pname == 0x85B2) { /* GL_UNPACK_CLIENT_STORAGE_APPLE */
        return;
    }
    if (pname == 0x0CF5) { /* GL_UNPACK_ALIGNMENT */
        st->unpack_alignment = (param > 0) ? param : 4;
    }
    if (pname != 0x0CF5 && pname != 0x0D05)
        return;
    if (st->hw_pixel_storei)
        st->hw_pixel_storei(ctx, pname, param);
}

/* Reusable texture staging scratch buffer (eliminates per-upload mmap/munmap + zero-fill page faults) */
static uint8_t *gTexScratch = NULL;
static size_t   gTexScratchCap = 0;

static uint8_t *get_tex_scratch(size_t need) {
    if (need <= gTexScratchCap && gTexScratch) return gTexScratch;
    size_t cap = (need + 65535u) & ~(size_t)65535u;
    if (cap < 65536u) cap = 65536u;
    uint8_t *p = (uint8_t *)realloc(gTexScratch, cap);
    if (!p) return NULL;
    gTexScratch = p;
    gTexScratchCap = cap;
    return p;
}

static void upload_npot_edge_clamp(N31GL2Ctx *st, void *ctx, uint32_t target, int level,
                                   uint32_t w, uint32_t h, uint32_t up_w, uint32_t up_h,
                                   uint32_t bpp, uint32_t format, uint32_t type,
                                   const uint8_t *src, uint32_t src_row, uint32_t align) {
    if (!src || !st->hw_tex_sub_image_2d) return;
    if (w < up_w) {
        static uint8_t col_strip[1024 * 4];
        uint8_t *cd = col_strip;
        uint32_t ch = (h <= 1024u) ? h : 1024u;
        for (uint32_t y = 0; y < ch; y++) {
            const uint8_t *sp = src + (size_t)y * src_row + (size_t)(w - 1u) * bpp;
            for (uint32_t k = 0; k < bpp; k++) cd[(size_t)y * bpp + k] = sp[k];
        }
        if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, 1);
        st->hw_tex_sub_image_2d(ctx, target, level, (int)w, 0, 1, (int)ch, format, type, col_strip);
        if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, (int)align);
    }
    if (h < up_h) {
        static uint8_t row_strip[1025 * 4];
        uint8_t *rd = row_strip;
        uint32_t cw = (w < up_w) ? (w + 1u) : w;
        if (cw > 1024u) cw = 1024u;
        const uint8_t *last = src + (size_t)(h - 1u) * src_row;
        size_t nb = (size_t)w * bpp;
        for (size_t k = 0; k < nb; k++) rd[k] = last[k];
        if (cw > w) {
            const uint8_t *lp = last + (size_t)(w - 1u) * bpp;
            for (uint32_t k = 0; k < bpp; k++) rd[nb + k] = lp[k];
        }
        if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, 1);
        st->hw_tex_sub_image_2d(ctx, target, level, 0, (int)h, (int)cw, 1, format, type, row_strip);
        if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, (int)align);
    }
}

static void gl2_tex_image_2d(void *ctx, uint32_t target, int level, int internalformat,
                             int width, int height, int border,
                             uint32_t format, uint32_t type, const void *pixels) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_tex_image_2d || st->client_active_tex >= GL_TEXTURE0 + 2) return;
    if (internalformat == 0x80E1) internalformat = 0x1908; /* GL_BGRA_EXT -> GL_RGBA */
    if (internalformat == 0x1903) internalformat = 0x1906; /* GL_RED_EXT -> GL_ALPHA */
    if (format == 0x1903) format = 0x1906;

    uint32_t bpp = gl_pixel_bytes(format, type);
    uint32_t align = (uint32_t)(st->unpack_alignment > 0 ? st->unpack_alignment : 4);
    uint32_t tight_row = (uint32_t)(width > 0 ? width : 0) * bpp;
    uint32_t std_row = (tight_row + align - 1u) & ~(align - 1u);
    uint32_t src_row = std_row;
    if (st->unpack_row_bytes > 0)
        src_row = (uint32_t)st->unpack_row_bytes;
    else if (st->unpack_row_length > 0)
        src_row = (((uint32_t)st->unpack_row_length * bpp) + align - 1u) & ~(align - 1u);

    uint32_t eff_w = (width > 0) ? (uint32_t)width : 0u;
    uint32_t eff_h = (height > 0) ? (uint32_t)height : 0u;
    int need_downsample = 0;
    if (eff_w > 1024u) { eff_w = 1024u; need_downsample = 1; }
    if (eff_h > 1024u) { eff_h = 1024u; need_downsample = 1; }

    uint32_t pot_w = eff_w ? next_pow2(eff_w) : 0u;
    uint32_t pot_h = eff_h ? next_pow2(eff_h) : 0u;
    int is_npot = (target == GL_TEXTURE_2D && level == 0 && eff_w > 0 && eff_h > 0 &&
                   (pot_w != eff_w || pot_h != eff_h));

    if (target == GL_TEXTURE_2D && level == 0) {
        uint32_t unit = *(const uint32_t *)((const uint8_t *)ctx + 0x364);
        if (unit < 2 && st->unit_tex_id[unit]) {
            if (is_npot)
                record_tex_meta(st->unit_tex_id[unit], eff_w, eff_h, pot_w, pot_h, 0);
            else
                remove_iosurf_tex(st->unit_tex_id[unit]);
        }
    }

    if ((need_downsample || is_npot || src_row != std_row) && width > 0 && height > 0) {
        uint32_t up_w = is_npot ? pot_w : eff_w;
        uint32_t up_h = is_npot ? pot_h : eff_h;

        /* Fast path 1: storage-only allocation (pixels == NULL) — zero heap alloc, zero twiddle! */
        if (!pixels) {
            st->hw_tex_image_2d(ctx, target, level, internalformat, (int)up_w, (int)up_h, border, format, type, NULL);
            return;
        }

        /* Fast path 2: NPOT without downsample — allocate POT storage with NULL (zero padding
         * twiddle / zero calloc page faults!), then upload ONLY the actual width x height rect! */
        if (!need_downsample && is_npot && st->hw_tex_sub_image_2d) {
            st->hw_tex_image_2d(ctx, target, level, internalformat, (int)up_w, (int)up_h, border, format, type, NULL);
            if (src_row == std_row) {
                st->hw_tex_sub_image_2d(ctx, target, level, 0, 0, width, height, format, type, pixels);
            } else {
                uint8_t *tmp = get_tex_scratch((size_t)tight_row * (size_t)height);
                if (tmp) {
                    const uint8_t *src = (const uint8_t *)pixels;
                    for (int y = 0; y < height; y++)
                        memcpy(tmp + (size_t)y * tight_row, src + (size_t)y * src_row, tight_row);
                    if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, 1);
                    st->hw_tex_sub_image_2d(ctx, target, level, 0, 0, width, height, format, type, tmp);
                    if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, (int)align);
                }
            }
            upload_npot_edge_clamp(st, ctx, target, level, eff_w, eff_h, up_w, up_h,
                                   bpp, format, type, (const uint8_t *)pixels, src_row, align);
            return;
        }

        /* Fast path 3: POT with custom row stride (no downsample) — pack tight into reusable scratch */
        if (!need_downsample && !is_npot) {
            uint8_t *tmp = get_tex_scratch((size_t)tight_row * (size_t)height);
            if (tmp) {
                const uint8_t *src = (const uint8_t *)pixels;
                for (int y = 0; y < height; y++)
                    memcpy(tmp + (size_t)y * tight_row, src + (size_t)y * src_row, tight_row);
                if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, 1);
                st->hw_tex_image_2d(ctx, target, level, internalformat, (int)up_w, (int)up_h, border, format, type, tmp);
                if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, (int)align);
                return;
            }
        }

        /* Rare downsample path (>1024px) */
        uint32_t dst_row = up_w * bpp;
        uint8_t *tmp = get_tex_scratch((size_t)up_h * (size_t)dst_row);
        if (tmp) {
            const uint8_t *src = (const uint8_t *)pixels;
            for (uint32_t y = 0; y < eff_h; y++) {
                uint32_t sy = (uint32_t)(((uint64_t)y * (uint64_t)height) / eff_h);
                const uint8_t *srow = src + (size_t)sy * src_row;
                uint8_t *drow = tmp + (size_t)y * dst_row;
                if (eff_w == (uint32_t)width) {
                    memcpy(drow, srow, tight_row);
                } else {
                    for (uint32_t x = 0; x < eff_w; x++) {
                        uint32_t sx = (uint32_t)(((uint64_t)x * (uint64_t)width) / eff_w);
                        memcpy(drow + (size_t)x * bpp, srow + (size_t)sx * bpp, bpp);
                    }
                }
                if (eff_w < up_w)
                    memcpy(drow + (size_t)eff_w * bpp, drow + (size_t)(eff_w - 1u) * bpp, bpp);
            }
            if (eff_h < up_h)
                memcpy(tmp + (size_t)eff_h * dst_row, tmp + (size_t)(eff_h - 1u) * dst_row,
                       (eff_w < up_w) ? ((size_t)(eff_w + 1u) * bpp) : ((size_t)eff_w * bpp));
            if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, 1);
            st->hw_tex_image_2d(ctx, target, level, internalformat, (int)up_w, (int)up_h, border, format, type, tmp);
            if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, (int)align);
            return;
        }
    }
    st->hw_tex_image_2d(ctx, target, level, internalformat, width, height, border, format, type, pixels);
}

static void gl2_tex_sub_image_2d(void *ctx, uint32_t target, int level, int xoff, int yoff,
                                 int width, int height, uint32_t format, uint32_t type, const void *pixels) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_tex_sub_image_2d || st->client_active_tex >= GL_TEXTURE0 + 2) return;
    if (format == 0x1903) format = 0x1906;
    uint32_t bpp = gl_pixel_bytes(format, type);
    uint32_t align = (uint32_t)(st->unpack_alignment > 0 ? st->unpack_alignment : 4);
    uint32_t tight_row = (uint32_t)(width > 0 ? width : 0) * bpp;
    uint32_t std_row = (tight_row + align - 1u) & ~(align - 1u);
    uint32_t src_row = std_row;
    if (st->unpack_row_bytes > 0)
        src_row = (uint32_t)st->unpack_row_bytes;
    else if (st->unpack_row_length > 0)
        src_row = (((uint32_t)st->unpack_row_length * bpp) + align - 1u) & ~(align - 1u);
    if (src_row != std_row && pixels && width > 0 && height > 0) {
        uint8_t *tmp = get_tex_scratch((size_t)tight_row * (size_t)height);
        if (tmp) {
            const uint8_t *src = (const uint8_t *)pixels;
            for (int y = 0; y < height; y++)
                memcpy(tmp + (size_t)y * tight_row, src + (size_t)y * src_row, tight_row);
            if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, 1);
            st->hw_tex_sub_image_2d(ctx, target, level, xoff, yoff, width, height, format, type, tmp);
            if (st->hw_pixel_storei && align != 1) st->hw_pixel_storei(ctx, 0x0CF5, (int)align);
            return;
        }
    }
    st->hw_tex_sub_image_2d(ctx, target, level, xoff, yoff, width, height, format, type, pixels);
}

static void gl2_note_frame_end(N31GL2Ctx *st) {
    st->frame_seq++;
    gGl2FrameSeq++;
    if (st->frame_seq == 5u || st->frame_seq == 60u || st->frame_seq == 200u) {
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "N31GLES2: f=%u draws=%u blend=%u opq_fast=%u twid=%u rect=%u twid_kb=%u\n",
                 st->frame_seq, st->frame_draws, st->frame_blend_draws, st->frame_opq_fast,
                 st->frame_twid_draws, st->frame_rect_draws, gTwidTotalBytes >> 10);
        gli_klog(msg);
    }
    st->frame_draws = 0;
    st->frame_blend_draws = 0;
    st->frame_opq_fast = 0;
    st->frame_twid_draws = 0;
    st->frame_rect_draws = 0;
    st->promoted_this_frame = 0;
}

static void gl2_bind_fb(void *ctx, uint32_t target, uint32_t fb) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (fb == 0 && st->drew_since_flush && st->hw_flush) {
        gl2_note_frame_end(st);
        st->drew_since_flush = 0;
        st->translucent_drawn = 0;
        st->fb_drawn_mask = 0;
        st->fb_present_mask = 0;
        st->fb_present_high = 0;
        st->last_screen_fb = 0;
        st->hw_flush(ctx);
    }
    if (fb != st->bound_fb) {
        st->bound_fb = fb;
        /* Binding a different FBO starts a fresh MBX tile scene on that target;
         * prior-draw preservation within the current frame is tracked by fb_present_mask,
         * while drew_since_flush tracks whether we have drawn into THIS scene yet. */
        st->drew_since_flush = 0;
        st->translucent_drawn = (fb < 64u)
            ? (uint8_t)((st->fb_present_mask >> fb) & 1ULL)
            : (uint8_t)st->fb_present_high;
    }
    st->cleared_since_flush = 0;
    if (st->hw_bind_fb)
        st->hw_bind_fb(ctx, target, fb);
}

static void gl2_discard_fb_ext(void *ctx, uint32_t target, int count, const uint32_t *attachments) {
    /* Forward directly to MBXGLEngine_hw _glDiscardFramebufferEXT_Exec (slot 838):
     * pure O(1) TBDR hint (no hw_finish stall!) that sets fbo->0x8c |= 1 so _PrepareToDraw
     * sets cc[0x8c] |= 2 and n31_mbx_hw skips the 414 KiB preserve_quad DRAM readback! */
    N31GL2Ctx *st = find_ctx(ctx);
    if (st && st->hw_discard_fb && count > 0 && attachments) {
        st->hw_discard_fb(ctx, target, count, attachments);
        for (int i = 0; i < count; i++) {
            if (attachments[i] == 0x8CE0u /* GL_COLOR_ATTACHMENT0 */ ||
                attachments[i] == 0x1800u /* GL_COLOR_EXT */)
                st->cleared_since_flush = 1;
        }
    }
}

static void *gl2_fence_sync_apple(void *ctx, uint32_t condition, uint32_t flags) {
    (void)condition; (void)flags;
    N31GL2Ctx *st = find_ctx(ctx);
    if (st && st->drew_since_flush && st->hw_flush) {
        st->drew_since_flush = 0;
        st->cleared_since_flush = 0;
        st->translucent_drawn = 0;
        st->fb_drawn_mask = 0;
        st->hw_flush(ctx);
    }
    return (void *)(uintptr_t)1;
}

static uint32_t gl2_client_wait_sync_apple(void *ctx, void *sync, uint32_t flags, uint64_t timeout) {
    (void)ctx; (void)sync; (void)flags; (void)timeout;
    return 0x911Cu; /* GL_ALREADY_SIGNALED_APPLE */
}

static void gl2_delete_sync_apple(void *ctx, void *sync) { (void)ctx; (void)sync; }
static void gl2_wait_sync_apple(void *ctx, void *sync, uint32_t flags, uint64_t timeout) {
    (void)ctx; (void)sync; (void)flags; (void)timeout;
}

static void demote_twiddled_iosurf_to_rect(N31GL2Ctx *st, void *ctx, uint32_t unit, N31IosurfTex *rt);

static void gl2_fb_tex2d(void *ctx, uint32_t target, uint32_t attachment,
                         uint32_t textarget, uint32_t texture, int level) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || !st->hw_fb_tex2d) return;
    N31IosurfTex *rt = texture ? find_iosurf_tex(texture) : NULL;
    if (rt) rt->never_twid = 1;
    if (textarget == GL_TEXTURE_2D && rt && !rt->is_rect && rt->iosurf_ref) {
        /* FBO color attachment backed by an IOSurface MUST be zero-copy RECT so
         * MIPI-DSI scanout / cross-process consumers see GPU writes directly! */
        uint32_t unit = *(const uint32_t *)((const uint8_t *)ctx + 0x364);
        if (unit >= 2) unit = 0;
        uint32_t saved_tex = st->unit_tex_id[unit];
        uint8_t saved_rect = st->unit_is_rect[unit];
        st->hw_bind_tex(ctx, GL_TEXTURE_2D, texture);
        demote_twiddled_iosurf_to_rect(st, ctx, unit, rt);
        if (saved_tex != texture) {
            st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, 0);
            st->unit_tex_id[unit] = saved_tex;
            st->unit_is_rect[unit] = saved_rect;
            if (saved_tex)
                st->hw_bind_tex(ctx, saved_rect ? GL_TEXTURE_RECTANGLE_EXT : GL_TEXTURE_2D, saved_tex);
        }
    }
    if (textarget == GL_TEXTURE_2D && rt && rt->is_rect)
        textarget = GL_TEXTURE_RECTANGLE_EXT;
    /* Reattaching color0 starts a fresh render target on this FBO (e.g. next swapchain
     * IOSurface), so allow the one-shot start-of-frame discard on its very first draw. */
    if (attachment == 0x8CE0u /* GL_COLOR_ATTACHMENT0 */) {
        if (st->bound_fb < 64u) st->fb_present_mask &= ~(1ULL << st->bound_fb);
        else st->fb_present_high = 0;
    }
    st->hw_fb_tex2d(ctx, target, attachment, textarget, texture, level);
}

/* ---- Fixed-function state materializer before every HW draw call ---- */

static void load_texmat_abcd(N31GL2Ctx *st, void *ctx, float ta, float tb, float tc, float td) {
    st->hw_matrix_mode(ctx, GL_TEXTURE);
    if (ta != 1.0f || tb != 1.0f || tc != 0.0f || td != 0.0f) {
        float m[16] = {
            ta,   0.0f, 0.0f, 0.0f,
            0.0f, tb,   0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            tc,   td,   0.0f, 1.0f
        };
        st->hw_load_matrixf(ctx, m);
    } else {
        st->hw_load_identity(ctx);
    }
}

static void load_texmat(N31GL2Ctx *st, void *ctx, const float tm[4], int has_tm, float sx, float sy) {
    float a = has_tm ? tm[0] : 1.0f;
    float b = has_tm ? tm[1] : 1.0f;
    float c = has_tm ? tm[2] : 0.0f;
    float d = has_tm ? tm[3] : 0.0f;
    load_texmat_abcd(st, ctx, a * sx, b * sy, c * sx, d * sy);
}

static void setup_tex0_env(N31GL2Ctx *st, void *ctx, const N31Program *p) {
    fn_texenvi_t tei = st->hw_texenvi;
    fn_texenvfv_t tefv = st->hw_texenvfv;
    switch (p->frag_mode) {
    case FRAG_S0:
    case FRAG_BLUR:
    case FRAG_MIX_S1_S0_CA:
        if (p->s0_mod == SMOD_OPAQUE_RGB) {
            float one[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            tefv(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, one);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_CONSTANT);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        } else if (p->s0_mod == SMOD_OPAQUE_GRAY) {
            float one[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            tefv(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, one);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_ALPHA);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_CONSTANT);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        } else if (p->s0_mod == SMOD_ALPHA_SPLAT) {
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_ALPHA);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        } else {
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        }
        break;

    case FRAG_COLOR_MUL_S0A:
        tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
        break;

    case FRAG_COLOR_MUL_INV_S0A:
        tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_ONE_MINUS_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        break;

    case FRAG_MIX_COLOR_S0_FX: {
        float c[4] = {0.0f, 0.0f, 0.0f, p->func_arg[0]};
        tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        tefv(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, c);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC2_RGB, GL_CONSTANT);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_INTERPOLATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC2_ALPHA, GL_CONSTANT);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND2_ALPHA, GL_SRC_ALPHA);
        break;
    }

    case FRAG_COLOR_MUL_S0:
    case FRAG_COLOR_MUL_S0_S1A:
    case FRAG_COLOR_MUL_S0_INV_S1A:
    default:
        if (p->s0_mod == SMOD_OPAQUE_RGB) {
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PRIMARY_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        } else if (p->s0_mod == SMOD_OPAQUE_GRAY) {
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PRIMARY_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_ALPHA);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        } else if (p->s0_mod == SMOD_ALPHA_SPLAT) {
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PRIMARY_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_ALPHA);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
        } else if (p->s0_mod == SMOD_ALPHA_ONLY) {
            float zero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
            tefv(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, zero);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_REPLACE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_CONSTANT);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PRIMARY_COLOR);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
            tei(ctx, GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
            tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
        } else {
            tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        }
        break;
    }
}

static void setup_tex1_env(N31GL2Ctx *st, void *ctx, const N31Program *p) {
    fn_texenvi_t tei = st->hw_texenvi;
    if (p->frag_mode == FRAG_MIX_S1_S0_CA) {
        tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC2_RGB, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_INTERPOLATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC2_ALPHA, GL_PRIMARY_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND2_ALPHA, GL_SRC_ALPHA);
    } else {
        int op = (p->frag_mode == FRAG_COLOR_MUL_S0_INV_S1A) ? GL_ONE_MINUS_SRC_ALPHA : GL_SRC_ALPHA;
        tei(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_RGB, GL_PREVIOUS);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_RGB, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_RGB, op);
        tei(ctx, GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_MODULATE);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC0_ALPHA, GL_PREVIOUS);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        tei(ctx, GL_TEXTURE_ENV, GL_SRC1_ALPHA, GL_TEXTURE);
        tei(ctx, GL_TEXTURE_ENV, GL_OPERAND1_ALPHA, op);
    }
}

static void gli_klog(const char *msg);

static void sync_twiddled_iosurf_if_dirty(N31GL2Ctx *st, void *ctx, uint32_t unit, N31IosurfTex *rt);

static int apply_gl2_state(N31GL2Ctx *st, void *ctx) {
    N31Program *p = get_prog(st, st->current_prog);
    if (!p) return 0;
    N31Attrib *attrs = ctx_attribs(st);

    /* Validate vertex position array BEFORE touching HW draw state — prevents NULL deref
     * in MBXGLEngine_hw _CopyVertexElementsMultipleSequential when CoreImage/GLES2 draws
     * with unbound attributes, unallocated VBOs, unsupported GLES1 types, or VAO switches. */
    if (p->attr_pos < 0 || p->attr_pos >= MAX_ATTRIBS || !attrs[p->attr_pos].enabled) {
        if (st->cached_vtx_cs != 1) {
            st->hw_disable_cs(ctx, GL_VERTEX_ARRAY);
            st->cached_vtx_cs = 1;
        }
        return 0;
    }
    {
        N31Attrib *pa = &attrs[p->attr_pos];
        int ptr_ok = pa->vbo ? vbo_has_data(pa->vbo) : (pa->ptr != NULL);
        if (!ptr_ok || !is_gl1_pos_type(pa->type)) {
            static int skip_pos_logs = 0;
            if (skip_pos_logs++ < 8) {
                char msg[160];
                snprintf(msg, sizeof(msg),
                         "N31GLES2: skip draw bad pos idx=%d size=%d type=0x%x vbo=%u ptr=%p vao=%u\n",
                         p->attr_pos, pa->size, pa->type, pa->vbo, pa->ptr, st->bound_vao);
                gli_klog(msg);
            }
            if (st->cached_vtx_cs != 1) {
                st->hw_disable_cs(ctx, GL_VERTEX_ARRAY);
                st->cached_vtx_cs = 1;
            }
            return 0;
        }
    }

    /* 1. Projection & Modelview matrices (cached to avoid redundant GL1 calls per quad) */
    if (!st->cached_mv_id) {
        st->hw_matrix_mode(ctx, GL_MODELVIEW);
        st->hw_load_identity(ctx);
        st->cached_mv_id = 1;
    }
    if (p->has_vmat) {
        if (st->cached_proj_valid != 2 || memcmp(st->cached_proj, p->vertex_matrix, 64) != 0) {
            st->hw_matrix_mode(ctx, GL_PROJECTION);
            st->hw_load_matrixf(ctx, p->vertex_matrix);
            memcpy(st->cached_proj, p->vertex_matrix, 64);
            st->cached_proj_valid = 2;
        }
    } else if (st->cached_proj_valid != 1) {
        st->hw_matrix_mode(ctx, GL_PROJECTION);
        st->hw_load_identity(ctx);
        st->cached_proj_valid = 1;
    }

    uint32_t cur_vbo = st->array_buf;
#define BIND_VBO(v) do { uint32_t _nv = (v); if (st->hw_bind_buf && _nv != cur_vbo) { st->hw_bind_buf(ctx, GL_ARRAY_BUFFER, _nv); cur_vbo = _nv; } } while (0)
#define SET_ACTIVE_TEX(u) do { uint32_t _u = (u); if (st->cached_active_tex != _u) { st->hw_active_tex(ctx, _u); st->cached_active_tex = _u; } } while (0)
#define SET_CLIENT_TEX(u) do { uint32_t _u = (u); if (st->cached_client_tex != _u) { st->hw_client_active_tex(ctx, _u); st->cached_client_tex = _u; } } while (0)

    /* 2. Vertex position (GLES 1.1 glVertexPointer only allows size 2 or 3; clamp vec4 -> 3) */
    {
        N31Attrib *a = &attrs[p->attr_pos];
        int vsize = (a->size > 3) ? 3 : ((a->size < 2) ? 2 : a->size);
        BIND_VBO(a->vbo);
        if (st->cached_vtx_cs != 2) {
            st->hw_enable_cs(ctx, GL_VERTEX_ARRAY);
            st->cached_vtx_cs = 2;
        }
        if (!st->cached_vtx_ptr_valid ||
            st->cached_vtx_vbo != a->vbo || st->cached_vtx_size != vsize ||
            st->cached_vtx_type != a->type || st->cached_vtx_stride != a->stride ||
            st->cached_vtx_ptr != a->ptr) {
            st->hw_vertex_ptr(ctx, vsize, a->type, a->stride, a->ptr);
            st->cached_vtx_vbo = a->vbo;
            st->cached_vtx_size = vsize;
            st->cached_vtx_type = a->type;
            st->cached_vtx_stride = a->stride;
            st->cached_vtx_ptr = a->ptr;
            st->cached_vtx_ptr_valid = 1;
        }
    }

    /* 3. Vertex color (an app shader that colors with a uniform and has no
     *    color varying ignores the per-vertex colors) */
    if (!(p->has_ucolor && !p->decls.frag_vec4_varying) &&
        p->attr_col >= 0 && p->attr_col < MAX_ATTRIBS && attrs[p->attr_col].enabled &&
        attrs[p->attr_col].size == 4 && is_gl1_col_type(attrs[p->attr_col].type) &&
        (attrs[p->attr_col].vbo ? vbo_has_data(attrs[p->attr_col].vbo) : (attrs[p->attr_col].ptr != NULL))) {
        N31Attrib *a = &attrs[p->attr_col];
        BIND_VBO(a->vbo);
        if (st->cached_col_cs != 2) {
            st->hw_enable_cs(ctx, GL_COLOR_ARRAY);
            st->cached_col_cs = 2;
        }
        st->hw_color_ptr(ctx, a->size, a->type, a->stride, a->ptr);
    } else {
        if (st->cached_col_cs != 1) {
            st->hw_disable_cs(ctx, GL_COLOR_ARRAY);
            st->cached_col_cs = 1;
        }
        float c0 = 1.0f, c1 = 1.0f, c2 = 1.0f, c3 = 1.0f;
        if (p->attr_col >= 0 && p->attr_col < MAX_ATTRIBS) {
            float *c = attrs[p->attr_col].const_val;
            c0 = c[0]; c1 = c[1]; c2 = c[2]; c3 = c[3];
        }
        if (p->has_ucolor) {
            c0 *= p->ucolor[0]; c1 *= p->ucolor[1]; c2 *= p->ucolor[2]; c3 *= p->ucolor[3];
        }
        if (!st->cached_col4_valid ||
            st->cached_col4[0] != c0 || st->cached_col4[1] != c1 ||
            st->cached_col4[2] != c2 || st->cached_col4[3] != c3) {
            st->hw_color4f(ctx, c0, c1, c2, c3);
            st->cached_col4[0] = c0; st->cached_col4[1] = c1;
            st->cached_col4[2] = c2; st->cached_col4[3] = c3;
            st->cached_col4_valid = 1;
        }
    }

    /* 4. Texture unit 0 */
    SET_ACTIVE_TEX(GL_TEXTURE0);
    SET_CLIENT_TEX(GL_TEXTURE0);
    if (p->has_t0 && p->frag_mode != FRAG_COLOR) {
        float sx = 1.0f, sy = 1.0f;
        N31IosurfTex *rt = find_iosurf_tex(st->unit_tex_id[0]);
        if (rt) {
            rt->last_frame = gGl2FrameSeq;
            if (rt->iosurf_ref) {
                uint8_t prev_r = st->unit_is_rect[0];
                sync_twiddled_iosurf_if_dirty(st, ctx, 0, rt);
                if (st->unit_is_rect[0] != prev_r)
                    rt = find_iosurf_tex(st->unit_tex_id[0]);
            }
        }
        if (st->unit_is_rect[0]) st->frame_rect_draws++;
        else st->frame_twid_draws++;
        if (st->unit_is_rect[0]) {
            /* MBXGLEngine_hw divides GL_TEXTURE_RECTANGLE_EXT UVs by (pot_w, pot_h),
             * so scale normalized GLES2 [0..1] texcoords by (w, h) -> exact [0..w/pot_w, 0..h/pot_h]! */
            if (rt) { sx = rt->w; sy = rt->h; }
            if (st->cached_tex0_mode != 3) {
                st->hw_disable(ctx, GL_TEXTURE_2D);
                st->hw_enable(ctx, GL_TEXTURE_RECTANGLE_EXT);
                st->cached_tex0_mode = 3;
            }
        } else {
            if (rt && !rt->is_rect && rt->pot_w > 0.0f && rt->pot_h > 0.0f) {
                sx = rt->w / rt->pot_w;
                sy = rt->h / rt->pot_h;
            }
            if (st->cached_tex0_mode != 2) {
                st->hw_disable(ctx, GL_TEXTURE_RECTANGLE_EXT);
                st->hw_enable(ctx, GL_TEXTURE_2D);
                st->cached_tex0_mode = 2;
            }
        }
        {
            float ta = (p->has_tm0 ? p->texmat0[0] : 1.0f) * sx;
            float tb = (p->has_tm0 ? p->texmat0[1] : 1.0f) * sy;
            float tc = (p->has_tm0 ? p->texmat0[2] : 0.0f) * sx;
            float td = (p->has_tm0 ? p->texmat0[3] : 0.0f) * sy;
            /* Pin 1px-wide / 1px-tall stretched strips (e.g. 1x96 translucent Lock/PowerOff
             * gradient bars) to the exact texel-0 center so GL_LINEAR never bleeds into
             * uninitialized padding at x=1 / y=1 (fixes iOS 4.3.5 right-half magenta tint). */
            if (rt) {
                if (rt->w <= 1.0f && (st->unit_is_rect[0] || rt->pot_w > 1.0f)) {
                    ta = 0.0f;
                    tc = st->unit_is_rect[0] ? 0.5f : (0.5f / rt->pot_w);
                }
                if (rt->h <= 1.0f && (st->unit_is_rect[0] || rt->pot_h > 1.0f)) {
                    tb = 0.0f;
                    td = st->unit_is_rect[0] ? 0.5f : (0.5f / rt->pot_h);
                }
            }
            int is_id = (ta == 1.0f && tb == 1.0f && tc == 0.0f && td == 0.0f);
            if (is_id) {
                if (st->cached_tm0_valid != 1) {
                    st->hw_matrix_mode(ctx, GL_TEXTURE);
                    st->hw_load_identity(ctx);
                    st->cached_tm0_valid = 1;
                }
            } else if (st->cached_tm0_valid != 2 ||
                       st->cached_tm0[0] != ta || st->cached_tm0[1] != tb ||
                       st->cached_tm0[2] != tc || st->cached_tm0[3] != td) {
                load_texmat_abcd(st, ctx, ta, tb, tc, td);
                st->cached_tm0[0] = ta; st->cached_tm0[1] = tb;
                st->cached_tm0[2] = tc; st->cached_tm0[3] = td;
                st->cached_tm0_valid = 2;
            }
        }
        uint32_t env_key = 0x80000000u | ((uint32_t)p->frag_mode << 8) | ((uint32_t)p->s0_mod << 2) | (p->has_t1 ? 1u : 0u);
        if (p->frag_mode == FRAG_MIX_COLOR_S0_FX || p->frag_mode == FRAG_MIX_S1_S0_CA || st->cached_tex0_env_key != env_key) {
            setup_tex0_env(st, ctx, p);
            st->cached_tex0_env_key = (p->frag_mode == FRAG_MIX_COLOR_S0_FX || p->frag_mode == FRAG_MIX_S1_S0_CA) ? 0u : env_key;
        }
        if (p->attr_tc0 >= 0 && p->attr_tc0 < MAX_ATTRIBS && attrs[p->attr_tc0].enabled &&
            attrs[p->attr_tc0].size >= 2 && attrs[p->attr_tc0].size <= 4 &&
            is_gl1_pos_type(attrs[p->attr_tc0].type) &&
            (attrs[p->attr_tc0].vbo ? vbo_has_data(attrs[p->attr_tc0].vbo) : (attrs[p->attr_tc0].ptr != NULL))) {
            N31Attrib *a = &attrs[p->attr_tc0];
            BIND_VBO(a->vbo);
            if (st->cached_tc0_cs != 2) {
                st->hw_enable_cs(ctx, GL_TEXTURE_COORD_ARRAY);
                st->cached_tc0_cs = 2;
            }
            if (!st->cached_tc0_ptr_valid ||
                st->cached_tc0_vbo != a->vbo || st->cached_tc0_size != a->size ||
                st->cached_tc0_type != a->type || st->cached_tc0_stride != a->stride ||
                st->cached_tc0_ptr != a->ptr) {
                st->hw_texcoord_ptr(ctx, a->size, a->type, a->stride, a->ptr);
                st->cached_tc0_vbo = a->vbo;
                st->cached_tc0_size = a->size;
                st->cached_tc0_type = a->type;
                st->cached_tc0_stride = a->stride;
                st->cached_tc0_ptr = a->ptr;
                st->cached_tc0_ptr_valid = 1;
            }
        } else {
            if (p->attr_tc0 >= 0 && p->attr_tc0 < MAX_ATTRIBS && attrs[p->attr_tc0].enabled) {
                static int skip_tc0_logs = 0;
                if (skip_tc0_logs++ < 8) {
                    N31Attrib *a = &attrs[p->attr_tc0];
                    char msg[160];
                    snprintf(msg, sizeof(msg),
                             "N31GLES2: bad tc0 idx=%d size=%d type=0x%x vbo=%u ptr=%p vao=%u\n",
                             p->attr_tc0, a->size, a->type, a->vbo, a->ptr, st->bound_vao);
                    gli_klog(msg);
                }
            }
            if (st->cached_tc0_cs != 1) {
                st->hw_disable_cs(ctx, GL_TEXTURE_COORD_ARRAY);
                st->cached_tc0_cs = 1;
            }
        }
    } else {
        if (st->cached_tex0_mode != 1) {
            st->hw_disable(ctx, GL_TEXTURE_2D);
            st->hw_disable(ctx, GL_TEXTURE_RECTANGLE_EXT);
            st->cached_tex0_mode = 1;
        }
        if (st->cached_tc0_cs != 1) {
            st->hw_disable_cs(ctx, GL_TEXTURE_COORD_ARRAY);
            st->cached_tc0_cs = 1;
        }
    }

    /* 5. Texture unit 1 (skip all 5 GL1 calls when unit 1 is already disabled!) */
    if (p->has_t1 && (p->frag_mode == FRAG_COLOR_MUL_S0_S1A ||
                      p->frag_mode == FRAG_COLOR_MUL_S0_INV_S1A ||
                      p->frag_mode == FRAG_MIX_S1_S0_CA)) {
        SET_ACTIVE_TEX(GL_TEXTURE1);
        SET_CLIENT_TEX(GL_TEXTURE1);
        st->cached_tex1_on = 2;
        float sx = 1.0f, sy = 1.0f;
        N31IosurfTex *rt = find_iosurf_tex(st->unit_tex_id[1]);
        if (rt && rt->iosurf_ref) {
            sync_twiddled_iosurf_if_dirty(st, ctx, 1, rt);
            rt = find_iosurf_tex(st->unit_tex_id[1]);
        }
        if (st->unit_is_rect[1]) {
            if (rt) { sx = rt->w; sy = rt->h; }
            st->hw_disable(ctx, GL_TEXTURE_2D);
            st->hw_enable(ctx, GL_TEXTURE_RECTANGLE_EXT);
        } else {
            if (rt && !rt->is_rect && rt->pot_w > 0.0f && rt->pot_h > 0.0f) {
                sx = rt->w / rt->pot_w;
                sy = rt->h / rt->pot_h;
            }
            st->hw_disable(ctx, GL_TEXTURE_RECTANGLE_EXT);
            st->hw_enable(ctx, GL_TEXTURE_2D);
        }
        {
            float ta = (p->has_tm1 ? p->texmat1[0] : 1.0f) * sx;
            float tb = (p->has_tm1 ? p->texmat1[1] : 1.0f) * sy;
            float tc = (p->has_tm1 ? p->texmat1[2] : 0.0f) * sx;
            float td = (p->has_tm1 ? p->texmat1[3] : 0.0f) * sy;
            if (rt) {
                if (rt->w <= 1.0f && (st->unit_is_rect[1] || rt->pot_w > 1.0f)) {
                    ta = 0.0f;
                    tc = st->unit_is_rect[1] ? 0.5f : (0.5f / rt->pot_w);
                }
                if (rt->h <= 1.0f && (st->unit_is_rect[1] || rt->pot_h > 1.0f)) {
                    tb = 0.0f;
                    td = st->unit_is_rect[1] ? 0.5f : (0.5f / rt->pot_h);
                }
            }
            load_texmat_abcd(st, ctx, ta, tb, tc, td);
        }
        setup_tex1_env(st, ctx, p);
        if (p->attr_tc1 >= 0 && p->attr_tc1 < MAX_ATTRIBS && attrs[p->attr_tc1].enabled &&
            attrs[p->attr_tc1].size >= 2 && attrs[p->attr_tc1].size <= 4 &&
            is_gl1_pos_type(attrs[p->attr_tc1].type) &&
            (attrs[p->attr_tc1].vbo ? vbo_has_data(attrs[p->attr_tc1].vbo) : (attrs[p->attr_tc1].ptr != NULL))) {
            N31Attrib *a = &attrs[p->attr_tc1];
            BIND_VBO(a->vbo);
            st->hw_enable_cs(ctx, GL_TEXTURE_COORD_ARRAY);
            st->hw_texcoord_ptr(ctx, a->size, a->type, a->stride, a->ptr);
        } else {
            st->hw_disable_cs(ctx, GL_TEXTURE_COORD_ARRAY);
        }
    } else if (st->cached_tex1_on != 1) {
        SET_ACTIVE_TEX(GL_TEXTURE1);
        SET_CLIENT_TEX(GL_TEXTURE1);
        st->hw_disable(ctx, GL_TEXTURE_2D);
        st->hw_disable(ctx, GL_TEXTURE_RECTANGLE_EXT);
        st->hw_disable_cs(ctx, GL_TEXTURE_COORD_ARRAY);
        st->cached_tex1_on = 1;
    }

    BIND_VBO(st->array_buf);
#undef BIND_VBO

    /* Restore caller's active texture unit */
    if (st->client_active_tex == GL_TEXTURE1) {
        SET_ACTIVE_TEX(GL_TEXTURE1);
    } else {
        SET_ACTIVE_TEX(GL_TEXTURE0);
    }
#undef SET_ACTIVE_TEX
#undef SET_CLIENT_TEX
    st->state_dirty = 0;
    return 1;
}

static void gli_klog(const char *msg);
static inline void sync_hw_blend(N31GL2Ctx *st, void *ctx);

/* Multi-pass additive Gaussian/box blur on PowerVR MBX Lite tile buffer.
 * Evaluates QuartzCore's separable blur shaders (5/9/13-tap odd, 4..14-tap even,
 * 4-tap asymmetric, 8-tap box) directly on the MBX hardware GPU! */
static int draw_blur_multipass(N31GL2Ctx *st, void *ctx, N31Program *p,
                               int is_elems, uint32_t mode,
                               int first, int count, uint32_t type, const void *indices) {
    if (!p || p->frag_mode != FRAG_BLUR || p->blur_num_offsets == 0)
        return 0;

    float taps[16][3]; /* dx, dy, weight */
    int ntaps = 0;

    if (p->blur_kind == BLUR_BOX8) {
        static const int box_idx[4] = { 0, 3, 5, 6 };
        for (int k = 0; k < 4; k++) {
            int bi = box_idx[k];
            if (bi < p->blur_num_offsets) {
                float ox = p->blur_offsets[bi][0];
                float oy = p->blur_offsets[bi][1];
                taps[ntaps][0] =  ox; taps[ntaps][1] =  oy; taps[ntaps][2] = 0.125f; ntaps++;
                taps[ntaps][0] = -ox; taps[ntaps][1] = -oy; taps[ntaps][2] = 0.125f; ntaps++;
            }
        }
    } else if (p->blur_kind == BLUR_ASYM4) {
        int n = p->blur_num_offsets;
        if (n > p->blur_num_weights) n = p->blur_num_weights;
        if (n > 4) n = 4;
        for (int k = 0; k < n; k++) {
            float w = p->blur_weights[k];
            if (w > 0.002f) {
                taps[ntaps][0] = p->blur_offsets[k][0];
                taps[ntaps][1] = p->blur_offsets[k][1];
                taps[ntaps][2] = w;
                ntaps++;
            }
        }
    } else if (p->blur_kind == BLUR_SYM_EVEN) {
        int n = p->blur_num_offsets;
        if (n > p->blur_num_weights) n = p->blur_num_weights;
        if (n > 7) n = 7;
        for (int k = 0; k < n; k++) {
            float w = p->blur_weights[k];
            if (w > 0.002f) {
                float ox = p->blur_offsets[k][0];
                float oy = p->blur_offsets[k][1];
                taps[ntaps][0] = -ox; taps[ntaps][1] = -oy; taps[ntaps][2] = w; ntaps++;
                taps[ntaps][0] =  ox; taps[ntaps][1] =  oy; taps[ntaps][2] = w; ntaps++;
            }
        }
    } else {
        /* BLUR_SYM_ODD (default): center (0,0)*w[0], then +/-offset[k-1]*w[k] */
        if (p->blur_num_weights > 0 && p->blur_weights[0] > 0.002f) {
            taps[ntaps][0] = 0.0f; taps[ntaps][1] = 0.0f; taps[ntaps][2] = p->blur_weights[0]; ntaps++;
        }
        int npairs = p->blur_num_offsets;
        if (p->blur_num_weights > 1 && npairs > p->blur_num_weights - 1)
            npairs = p->blur_num_weights - 1;
        if (npairs > 6) npairs = 6;
        for (int k = 0; k < npairs; k++) {
            float w = p->blur_weights[k + 1];
            if (w > 0.002f) {
                float ox = p->blur_offsets[k][0];
                float oy = p->blur_offsets[k][1];
                taps[ntaps][0] = -ox; taps[ntaps][1] = -oy; taps[ntaps][2] = w; ntaps++;
                taps[ntaps][0] =  ox; taps[ntaps][1] =  oy; taps[ntaps][2] = w; ntaps++;
            }
        }
    }

    if (ntaps <= 1)
        return 0;

    /* Normalize weights slightly if tail taps were dropped so brightness stays exact */
    float wsum = 0.0f;
    for (int i = 0; i < ntaps; i++) wsum += taps[i][2];
    if (wsum > 0.1f && (wsum < 0.99f || wsum > 1.01f)) {
        float inv = 1.0f / wsum;
        for (int i = 0; i < ntaps; i++) taps[i][2] *= inv;
    }

    /* Compute texture-space scale (sx, sy) matching apply_gl2_state() */
    float sx = 1.0f, sy = 1.0f;
    N31IosurfTex *rt = find_iosurf_tex(st->unit_tex_id[0]);
    if (st->unit_is_rect[0]) {
        if (rt) { sx = rt->w; sy = rt->h; }
    } else if (rt && !rt->is_rect && rt->pot_w > 0.0f && rt->pot_h > 0.0f) {
        sx = rt->w / rt->pot_w;
        sy = rt->h / rt->pot_h;
    }

    float a = p->has_tm0 ? p->texmat0[0] : 1.0f;
    float b = p->has_tm0 ? p->texmat0[1] : 1.0f;
    float c = p->has_tm0 ? p->texmat0[2] : 0.0f;
    float d = p->has_tm0 ? p->texmat0[3] : 0.0f;

    st->hw_active_tex(ctx, GL_TEXTURE0);
    st->hw_disable_cs(ctx, GL_COLOR_ARRAY);
    st->hw_texenvi(ctx, GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    st->hw_disable(ctx, GL_BLEND);

    for (int i = 0; i < ntaps; i++) {
        float w = taps[i][2];
        if (w > 1.0f) w = 1.0f;
        float tm[4] = { a, b, c + taps[i][0] * a, d + taps[i][1] * b };
        load_texmat(st, ctx, tm, 1, sx, sy);
        st->hw_color4f(ctx, w, w, w, w);
        if (i == 1) {
            st->hw_enable(ctx, GL_BLEND);
            if (st->hw_blend_func)
                st->hw_blend_func(ctx, GL_ONE, GL_ONE);
        }
        if (is_elems)
            st->hw_draw_elems(ctx, mode, count, type, indices);
        else
            st->hw_draw_arrays(ctx, mode, first, count);
    }

    /* Restore caller's blend & matrix state */
    st->hw_blend_on = 1;
    st->hw_blend_func_valid = 0;
    if (st->hw_blend_func) {
        st->hw_blend_func(ctx, st->blend_src, st->blend_dst);
        st->hw_blend_src = st->blend_src;
        st->hw_blend_dst = st->blend_dst;
        st->hw_blend_func_valid = 1;
    }
    sync_hw_blend(st, ctx);
    st->cached_tex0_env_key = 0;
    st->cached_tm0_valid = 0;
    st->cached_col4_valid = 0;
    st->cached_vtx_ptr_valid = 0;
    st->cached_tc0_ptr_valid = 0;
    st->cached_col_cs = 1;
    st->cached_active_tex = GL_TEXTURE0;
    st->state_dirty = 1;
    st->drew_since_flush = 1;
    if (st->bound_fb < 32u) st->fb_drawn_mask |= (1u << st->bound_fb);
    if (st->bound_fb < 64u) st->fb_present_mask |= (1ULL << st->bound_fb);
    else st->fb_present_high = 1;

    static int blur_logged = 0;
    if (blur_logged < 6) {
        blur_logged++;
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "N31GLES2: HW BLUR #%d kind=%u taps=%d w0=%.3f off0=(%.2f,%.2f) tm0=(%.3f,%.3f)\n",
                 blur_logged, p->blur_kind, ntaps, taps[0][2],
                 p->blur_offsets[0][0], p->blur_offsets[0][1], a, b);
        gli_klog(msg);
    }
    return 1;
}

/* If this is the first draw of an uncleared pass, has no partial-damage scissor rect,
 * and either starts a fresh CA_DISABLE_DIRTY_REGIONS 240x432 swapchain frame OR is a
 * mathematically proven opaque fullscreen quad (client array, VBO, or FRAG_BLUR pass 0)
 * covering [-1..1]x[-1..1], issue hw_discard_fb(GL_COLOR_ATTACHMENT0) so MBXGLEngine
 * sets cc[0x8c]|=2 and n31_mbx_hw skips the redundant preserve_quad DRAM readback! */
static void maybe_clear_fullscreen_opaque(N31GL2Ctx *st, void *ctx, N31Program *p,
                                          int first, int count, int is_elems,
                                          uint32_t elem_type, const void *indices) {
    if (st->drew_since_flush || st->cleared_since_flush || !st->hw_discard_fb) return;
    static int s_no_dirty_regions = -1;
    if (s_no_dirty_regions < 0) {
        const char *e = getenv("CA_DISABLE_DIRTY_REGIONS");
        s_no_dirty_regions = (e && e[0] == '1') ? 1 : 0;
    }
    /* Double/triple-buffered compositor swapchain detection:
     * Switching to a DIFFERENT 240x432 FBO (FBO B != FBO A) proves a new frame began,
     * so clear ALL swapchain/scratch FBO bits in fb_present_mask! */
    if (s_no_dirty_regions && st->vp_w == 240 && st->vp_h == 432 && st->bound_fb != 0u &&
        st->bound_fb != st->last_screen_fb) {
        st->fb_present_mask = 0;
        st->fb_present_high = 0;
        st->last_screen_fb = st->bound_fb;
    }
    /* Never discard the color buffer on a partial-damage scissored draw (e.g. iOS 4.3.5
     * QuartzCore dirty-region updates, which ignore CA_DISABLE_DIRTY_REGIONS=1 and
     * redraw only a horizontal sub-band with glScissor — discarding would wipe outside tiles black!). */
    if (st->scissor_enabled &&
        (st->sc_x > 0 || st->sc_y > 0 || (st->vp_w > 0 && st->sc_w < st->vp_w) || (st->vp_h > 0 && st->sc_h < st->vp_h)))
        return;
    int drawn_this_frame = (st->bound_fb < 64u)
        ? (int)((st->fb_present_mask >> st->bound_fb) & 1ULL)
        : st->fb_present_high;
    /* When CA_DISABLE_DIRTY_REGIONS=1 (backboardd/SpringBoard compositor on iOS 5+),
     * every un-scissored fullscreen 240x432 pass redraws 100% of the back buffer from scratch —
     * ONLY on the very first draw to this FBO in this frame! */
    if (!drawn_this_frame && s_no_dirty_regions && st->vp_w == 240 && st->vp_h == 432) {
        static const uint32_t att_color0 = 0x8CE0u; /* GL_COLOR_ATTACHMENT0 */
        st->hw_discard_fb(ctx, 0x8D40u /* GL_FRAMEBUFFER */, 1, &att_color0);
        st->cleared_since_flush = 1;
        return;
    }
    /* Exact mathematical fullscreen-opaque proof (even on reused offscreen blur/backdrop
     * scratch FBOs such as 64x64 / 128x64 where drawn_this_frame may already be 1):
     * draw_blur_multipass() pass 0 unconditionally disables GL_BLEND, so FRAG_BLUR with
     * >= 1 offset/weight pair is guaranteed opaque on pass 0. */
    int is_opaque_draw = (!st->hw_blend_on) ||
        (p && p->frag_mode == FRAG_BLUR && p->blur_num_offsets > 0 && p->blur_num_weights > 0);
    if (!is_opaque_draw) return;
    if (!p || p->attr_pos < 0 || p->attr_pos >= MAX_ATTRIBS) return;
    N31Attrib *a = &ctx_attribs(st)[p->attr_pos];
    if (!a->enabled || a->size < 2 || count < 3 || count > 6)
        return;
    int elem_sz = 0;
    if (a->type == GL_FLOAT) elem_sz = 4;
    else if (a->type == 0x1402u /* GL_SHORT */ && !a->normalized) elem_sz = 2;
    else return;

    const uint8_t *vbase = NULL;
    uintptr_t vlimit = 0;
    if (a->vbo == 0u) {
        if (!a->ptr) return;
        vbase = (const uint8_t *)a->ptr;
        vlimit = 0x7fffffffu;
    } else {
        N31VboMeta *vm = vbo_find(a->vbo, 0);
        if (!vbo_shadow_lookup(vm, (uintptr_t)a->ptr, &vbase, &vlimit)) return;
    }

    const uint8_t *ibase = NULL;
    uintptr_t ilimit = 0;
    int idx_sz = 0;
    if (is_elems) {
        if (elem_type == 0x1401u /* GL_UNSIGNED_BYTE */) idx_sz = 1;
        else if (elem_type == 0x1403u /* GL_UNSIGNED_SHORT */) idx_sz = 2;
        else return;
        if (st->elem_buf == 0u) {
            if (!indices) return;
            ibase = (const uint8_t *)indices;
            ilimit = (uintptr_t)(count * idx_sz);
        } else {
            N31VboMeta *em = vbo_find(st->elem_buf, 0);
            if (!vbo_shadow_lookup(em, (uintptr_t)indices, &ibase, &ilimit))
                return;
        }
        if (ilimit < (uintptr_t)(count * idx_sz)) return;
    }

    int stride = a->stride ? a->stride : (a->size * elem_sz);
    if (stride < a->size * elem_sz) return;
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    const float *m = p->has_vmat ? p->vertex_matrix : NULL;
    for (int i = 0; i < count; i++) {
        uint32_t vi;
        if (is_elems) {
            vi = (idx_sz == 1) ? (uint32_t)ibase[i] : (uint32_t)*(const uint16_t *)(ibase + i * 2);
        } else {
            vi = (uint32_t)(first + i);
        }
        uintptr_t voff = (uintptr_t)vi * (uintptr_t)stride;
        if (voff + (uintptr_t)(a->size * elem_sz) > vlimit) return;
        float x, y, z = 0.0f, w = 1.0f;
        if (elem_sz == 4) {
            const float *v = (const float *)(vbase + voff);
            x = v[0]; y = v[1];
            if (a->size >= 3) z = v[2];
            if (a->size >= 4) w = v[3];
        } else {
            const int16_t *v = (const int16_t *)(vbase + voff);
            x = (float)v[0]; y = (float)v[1];
            if (a->size >= 3) z = (float)v[2];
            if (a->size >= 4) w = (float)v[3];
        }
        float nx, ny, nw;
        if (m) {
            nx = m[0]*x + m[4]*y + m[8]*z + m[12]*w;
            ny = m[1]*x + m[5]*y + m[9]*z + m[13]*w;
            nw = m[3]*x + m[7]*y + m[11]*z + m[15]*w;
            if (nw != 0.0f && nw != 1.0f) { nx /= nw; ny /= nw; }
        } else {
            nx = x; ny = y;
        }
        if (nx < minx) minx = nx;
        if (nx > maxx) maxx = nx;
        if (ny < miny) miny = ny;
        if (ny > maxy) maxy = ny;
    }
    if (minx <= -0.995f && maxx >= 0.995f && miny <= -0.995f && maxy >= 0.995f) {
        static const uint32_t att_color0 = 0x8CE0u; /* GL_COLOR_ATTACHMENT0 */
        st->hw_discard_fb(ctx, 0x8D40u /* GL_FRAMEBUFFER */, 1, &att_color0);
        st->cleared_since_flush = 1;
    }
}

/* Painter's-order-safe PowerVR MBX Lite Opaque HSR fast-path:
 * Before the first genuinely translucent draw in a scene/FBO, any draw whose shader
 * output alpha is mathematically 1.0 under (ONE|SRC_ALPHA, ONE_MINUS_SRC_ALPHA) is
 * bit-exact identical with HW GL_BLEND disabled — routing wallpaper, app windows, and
 * opaque backgrounds through MBX's hardware Hidden-Surface-Removal (HSR) pass! */
static inline void sync_draw_hw_blend(N31GL2Ctx *st, void *ctx, const N31Program *p) {
    uint8_t want_blend = 0u;
    if (st->blend_enabled && !(st->blend_src == GL_ONE && st->blend_dst == GL_ZERO)) {
        int guaranteed_opq = 0;
        if (!st->translucent_drawn && p && p->frag_mode != FRAG_BLUR && !p->has_t1 &&
            st->cached_col_cs != 2 &&
            (st->blend_src == GL_ONE || st->blend_src == GL_SRC_ALPHA) &&
            st->blend_dst == GL_ONE_MINUS_SRC_ALPHA) {
            if (p->frag_mode == FRAG_S0 &&
                (p->s0_mod == SMOD_OPAQUE_RGB || p->s0_mod == SMOD_OPAQUE_GRAY)) {
                guaranteed_opq = 1;
            } else if (p->frag_mode == FRAG_COLOR_MUL_S0 &&
                       (p->s0_mod == SMOD_OPAQUE_RGB || p->s0_mod == SMOD_OPAQUE_GRAY) &&
                       st->cached_col4_valid && st->cached_col4[3] >= 0.996f) {
                guaranteed_opq = 1;
            } else if (p->frag_mode == FRAG_COLOR &&
                       st->cached_col4_valid && st->cached_col4[3] >= 0.996f) {
                guaranteed_opq = 1;
            }
        }
        want_blend = guaranteed_opq ? 0u : 1u;
    }
    if (want_blend != st->hw_blend_on) {
        st->hw_blend_on = want_blend;
        if (want_blend) { if (st->hw_enable) st->hw_enable(ctx, GL_BLEND); }
        else            { if (st->hw_disable) st->hw_disable(ctx, GL_BLEND); }
    }
    if (want_blend)
        st->translucent_drawn = 1;
}

static void gl2_draw_arrays(void *ctx, uint32_t mode, int first, int count) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || count <= 0) return;
    N31Program *p = get_prog(st, st->current_prog);
    if (p && p->frag_mode == FRAG_ZERO) return;
    if (!apply_gl2_state(st, ctx)) return;
    sync_draw_hw_blend(st, ctx, p);
    maybe_clear_fullscreen_opaque(st, ctx, p, first, count, 0, 0, NULL);
    if (p && p->frag_mode == FRAG_BLUR &&
        draw_blur_multipass(st, ctx, p, 0, mode, first, count, 0, NULL))
        return;
    st->frame_draws++;
    if (st->hw_blend_on) st->frame_blend_draws++;
    else if (st->blend_enabled) st->frame_opq_fast++;
    st->drew_since_flush = 1;
    if (st->bound_fb < 32u) st->fb_drawn_mask |= (1u << st->bound_fb);
    if (st->bound_fb < 64u) st->fb_present_mask |= (1ULL << st->bound_fb);
    else st->fb_present_high = 1;
    st->hw_draw_arrays(ctx, mode, first, count);
}

static void gl2_draw_elements(void *ctx, uint32_t mode, int count, uint32_t type, const void *indices) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st || count <= 0) return;
    if (st->elem_buf ? !vbo_has_data(st->elem_buf) : (indices == NULL)) return;
    N31Program *p = get_prog(st, st->current_prog);
    if (p && p->frag_mode == FRAG_ZERO) return;
    if (!apply_gl2_state(st, ctx)) return;
    sync_draw_hw_blend(st, ctx, p);
    if (!st->drew_since_flush && !st->cleared_since_flush) {
        maybe_clear_fullscreen_opaque(st, ctx, p, 0, count, 1, type, indices);
    }
    if (p && p->frag_mode == FRAG_BLUR &&
        draw_blur_multipass(st, ctx, p, 1, mode, 0, count, type, indices))
        return;
    st->frame_draws++;
    if (st->hw_blend_on) st->frame_blend_draws++;
    else if (st->blend_enabled) st->frame_opq_fast++;
    st->drew_since_flush = 1;
    if (st->bound_fb < 32u) st->fb_drawn_mask |= (1u << st->bound_fb);
    if (st->bound_fb < 64u) st->fb_present_mask |= (1ULL << st->bound_fb);
    else st->fb_present_high = 1;
    st->hw_draw_elems(ctx, mode, count, type, indices);
}

/* ---- Queries & Apple extensions ---- */

static const uint8_t *gl2_get_string(void *ctx, uint32_t name) {
    N31GL2Ctx *st = find_ctx(ctx);
    const uint8_t *res = (const uint8_t *)"";
    if (name == GL_VERSION)
        res = (const uint8_t *)"OpenGL ES 2.0 IMGSGX535-N31MBX";
    else if (name == GL_RENDERER)
        res = (const uint8_t *)"PowerVR MBX Lite (N31 GLES2)";
    else if (st && st->hw_get_string)
        res = st->hw_get_string(ctx, name);
    return res;
}

static void gl2_get_integerv(void *ctx, uint32_t pname, int *params) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!params) return;
    switch (pname) {
    case GL_MAX_TEXTURE_IMAGE_UNITS:
    case GL_MAX_COMBINED_TEX_UNITS:
        *params = 8; /* ES2 spec minimum & iOS 7 QuartzCore requires >= 3; units >= 2 virtualized safely */
        return;
    case GL_MAX_VERTEX_TEX_UNITS:
        *params = 0;
        return;
    case GL_MAX_VERTEX_ATTRIBS:
        *params = MAX_ATTRIBS;
        return;
    case GL_MAX_VARYING_VECTORS:
        *params = 8;
        return;
    case GL_MAX_VERTEX_UNIFORM_VECS:
        *params = 128;
        return;
    case GL_MAX_FRAGMENT_UNIFORM_VECS:
        *params = 64;
        return;
    case GL_SHADER_COMPILER:
        *params = GL_TRUE;
        return;
    case GL_NUM_SHADER_BINARY_FORMATS:
        *params = 0;
        return;
    case GL_CURRENT_PROGRAM:
        *params = st ? (int)st->current_prog : 0;
        return;
    default:
        if (st && st->hw_get_intv)
            st->hw_get_intv(ctx, pname, params);
        return;
    }
}

static void gl2_fb_param_apple(void *ctx, uint32_t target, uint32_t pname, int param) {
    (void)ctx; (void)target; (void)pname; (void)param;
}

static void gl2_finish_object_apple(void *ctx, uint32_t obj, int name) {
    (void)obj; (void)name;
    N31GL2Ctx *st = find_ctx(ctx);
    if (st && st->hw_finish) {
        st->drew_since_flush = 0;
        st->cleared_since_flush = 0;
        st->translucent_drawn = 0;
        st->fb_drawn_mask = 0;
        st->hw_finish(ctx);
    }
}

static void gl2_finish(void *ctx) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (st) {
        if (st->drew_since_flush) gl2_note_frame_end(st);
        st->drew_since_flush = 0;
        st->cleared_since_flush = 0;
        st->translucent_drawn = 0;
        st->fb_drawn_mask = 0;
        if (st->hw_finish) st->hw_finish(ctx);
    }
}

static void gl2_flush(void *ctx) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (st->drew_since_flush) gl2_note_frame_end(st);
    st->drew_since_flush = 0;
    st->cleared_since_flush = 0;
    st->translucent_drawn = 0;
    st->fb_drawn_mask = 0;
    if (st->hw_flush)
        st->hw_flush(ctx);
}

static void gl2_clear(void *ctx, uint32_t mask) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (st && (mask & GL_COLOR_BUFFER_BIT)) {
        if (!st->drew_since_flush && !st->cleared_since_flush && st->hw_discard_fb &&
            !(st->scissor_enabled &&
              (st->sc_x > 0 || st->sc_y > 0 ||
               (st->vp_w > 0 && st->sc_w < st->vp_w) ||
               (st->vp_h > 0 && st->sc_h < st->vp_h)))) {
            static const uint32_t att_color0 = 0x8CE0u; /* GL_COLOR_ATTACHMENT0 */
            st->hw_discard_fb(ctx, 0x8D40u /* GL_FRAMEBUFFER */, 1, &att_color0);
        }
        st->cleared_since_flush = 1;
        if (!st->scissor_enabled)
            st->translucent_drawn = 0;
    }
    if (st && st->hw_clear)
        st->hw_clear(ctx, mask);
}

static inline void sync_hw_blend(N31GL2Ctx *st, void *ctx) {
    /* PowerVR MBX Lite TBDR Opaque HSR optimization:
     * When blend_src == GL_ONE && blend_dst == GL_ZERO, blending is mathematically
     * identical to GL_BLEND disabled, EXCEPT disabling HW GL_BLEND places the quad
     * into MBX Lite's hardware Opaque Hidden-Surface-Removal (HSR) pass instead of
     * the slower Translucent pass! */
    uint8_t want = (st->blend_enabled && !(st->blend_src == GL_ONE && st->blend_dst == GL_ZERO)) ? 1u : 0u;
    if (want != st->hw_blend_on) {
        st->hw_blend_on = want;
        if (want) { if (st->hw_enable) st->hw_enable(ctx, GL_BLEND); }
        else      { if (st->hw_disable) st->hw_disable(ctx, GL_BLEND); }
    }
}

static void gl2_scissor(void *ctx, int x, int y, int w, int h) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (st->hw_sc_valid && st->sc_x == x && st->sc_y == y && st->sc_w == w && st->sc_h == h)
        return;
    st->sc_x = x; st->sc_y = y; st->sc_w = w; st->sc_h = h;
    st->hw_sc_valid = 1;
    if (st->hw_scissor) st->hw_scissor(ctx, x, y, w, h);
}

static void gl2_viewport(void *ctx, int x, int y, int w, int h) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (st->hw_vp_valid && st->vp_x == x && st->vp_y == y && st->vp_w == w && st->vp_h == h)
        return;
    st->vp_x = x; st->vp_y = y; st->vp_w = w; st->vp_h = h;
    st->hw_vp_valid = 1;
    if (st->hw_viewport) st->hw_viewport(ctx, x, y, w, h);
}

static void gl2_enable(void *ctx, uint32_t cap) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (cap == GL_BLEND) {
        st->blend_enabled = 1;
        sync_hw_blend(st, ctx);
        return;
    }
    if (cap == GL_SCISSOR_TEST) {
        if (st->hw_scissor_valid && st->scissor_enabled == 1) return;
        st->scissor_enabled = 1;
        st->hw_scissor_valid = 1;
    }
    if (st->hw_enable) st->hw_enable(ctx, cap);
}

static void gl2_disable(void *ctx, uint32_t cap) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    if (cap == GL_BLEND) {
        st->blend_enabled = 0;
        sync_hw_blend(st, ctx);
        return;
    }
    if (cap == GL_SCISSOR_TEST) {
        if (st->hw_scissor_valid && st->scissor_enabled == 0) return;
        st->scissor_enabled = 0;
        st->hw_scissor_valid = 1;
    }
    if (st->hw_disable) st->hw_disable(ctx, cap);
}

static void gl2_blend_func(void *ctx, uint32_t sfactor, uint32_t dfactor) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (!st) return;
    st->blend_src = sfactor;
    st->blend_dst = dfactor;
    sync_hw_blend(st, ctx);
    if (!st->hw_blend_func_valid || st->hw_blend_src != sfactor || st->hw_blend_dst != dfactor) {
        st->hw_blend_src = sfactor;
        st->hw_blend_dst = dfactor;
        st->hw_blend_func_valid = 1;
        if (st->hw_blend_func) st->hw_blend_func(ctx, sfactor, dfactor);
    }
}

static void gl2_blend_func_separate(void *ctx, uint32_t srgb, uint32_t drgb, uint32_t sa, uint32_t da) {
    (void)sa; (void)da;
    gl2_blend_func(ctx, srgb, drgb);
}

static void gl2_noop_1(void *ctx) { (void)ctx; }
static void gl2_noop_2(void *ctx, uint32_t a) { (void)ctx; (void)a; }
static void gl2_noop_3(void *ctx, uint32_t a, uint32_t b) { (void)ctx; (void)a; (void)b; }

/* ---- EGL Interface Wrapper ---- */

typedef int  (*fn_create_sg_t)(void **sg_out);
typedef void (*fn_destroy_sg_t)(void *sg);
typedef int  (*fn_create_ctx_t)(void *sg, void **disp, void **disp2, void **ctx_out);
typedef int  (*fn_destroy_ctx_t)(void *ctx);
typedef int  (*fn_attach_img_t)(void *ctx, uint32_t target, void *surface);
typedef int  (*fn_bind_view_t)(void *ctx, void *drawable, uint32_t retained, uint32_t format);
typedef int  (*fn_present_view_t)(void *ctx);

static uint32_t gWrapEgl[32];
static fn_create_sg_t    gHwCreateSG    = NULL;
static fn_destroy_sg_t   gHwDestroySG   = NULL;
static fn_create_ctx_t   gHwCreateCtx   = NULL;
static fn_destroy_ctx_t  gHwDestroyCtx  = NULL;
static fn_attach_img_t   gHwAttachImg   = NULL;
static fn_bind_view_t    gHwBindView    = NULL;
static fn_present_view_t gHwPresentView = NULL;

typedef uint32_t (*fn_iosurf_u32_t)(void *);
typedef size_t   (*fn_iosurf_sz_t)(void *);
typedef void *   (*fn_iosurf_ptr_t)(void *);
typedef int      (*fn_iosurf_lock_t)(void *, uint32_t, uint32_t *);

static fn_iosurf_u32_t  gFnIOSurfGetFmt  = NULL;
static fn_iosurf_u32_t  gFnIOSurfGetID   = NULL;
static fn_iosurf_sz_t   gFnIOSurfGetW    = NULL;
static fn_iosurf_sz_t   gFnIOSurfGetH    = NULL;
static fn_iosurf_sz_t   gFnIOSurfGetBPR  = NULL;
static fn_iosurf_ptr_t  gFnIOSurfGetBase = NULL;
static fn_iosurf_u32_t  gFnIOSurfGetSeed = NULL;
static fn_iosurf_lock_t gFnIOSurfLock    = NULL;
static fn_iosurf_lock_t gFnIOSurfUnlock  = NULL;

static void ensure_iosurf_syms(void) {
    if (gFnIOSurfGetFmt) return;
    void *rtld_default = (void *)(intptr_t)-2;
    gFnIOSurfGetFmt  = (fn_iosurf_u32_t)dlsym(rtld_default, "IOSurfaceGetPixelFormat");
    gFnIOSurfGetID   = (fn_iosurf_u32_t)dlsym(rtld_default, "IOSurfaceGetID");
    gFnIOSurfGetW    = (fn_iosurf_sz_t)dlsym(rtld_default, "IOSurfaceGetWidth");
    gFnIOSurfGetH    = (fn_iosurf_sz_t)dlsym(rtld_default, "IOSurfaceGetHeight");
    gFnIOSurfGetBPR  = (fn_iosurf_sz_t)dlsym(rtld_default, "IOSurfaceGetBytesPerRow");
    gFnIOSurfGetBase = (fn_iosurf_ptr_t)dlsym(rtld_default, "IOSurfaceGetBaseAddress");
    gFnIOSurfGetSeed = (fn_iosurf_u32_t)dlsym(rtld_default, "IOSurfaceGetSeed");
    gFnIOSurfLock    = (fn_iosurf_lock_t)dlsym(rtld_default, "IOSurfaceLock");
    gFnIOSurfUnlock  = (fn_iosurf_lock_t)dlsym(rtld_default, "IOSurfaceUnlock");
    if (!gFnCFRetain)  gFnCFRetain  = (void *(*)(void *))dlsym(rtld_default, "CFRetain");
    if (!gFnCFRelease) gFnCFRelease = (void (*)(void *))dlsym(rtld_default, "CFRelease");
}

/* Evict least-recently-used stale twiddled IOSurface(s) back to zero-copy RECT
 * so newly active screens/apps always stay Morton-twiddled within 2.5 MiB wired RAM. */
static int evict_lru_twiddled_iosurf(N31GL2Ctx *st, void *ctx, uint32_t unit,
                                     uint32_t keep_tex_id, uint32_t need_bytes) {
    uint8_t saved_rect = st->unit_is_rect[unit];
    int evicted_any = 0;
    while (gTwidTotalBytes + need_bytes > N31_TWID_BUDGET_BYTES) {
        N31IosurfTex *victim = NULL;
        for (int i = 0; i < MAX_IOSURF_TEX; i++) {
            N31IosurfTex *t = &gIosurfTex[i];
            if (t->id == 0 || t->id == 0xFFFFFFFFu || t->id == keep_tex_id) continue;
            if (t->is_rect || !t->iosurf_ref || !t->twid_bytes) continue;
            /* Never evict a texture already sampled during the current frame */
            if (t->last_frame >= gGl2FrameSeq) continue;
            if (!victim || t->last_frame < victim->last_frame ||
                (t->last_frame == victim->last_frame && t->twid_bytes > victim->twid_bytes)) {
                victim = t;
            }
        }
        if (!victim) break;
        if (!evicted_any && saved_rect) {
            st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, 0);
        }
        st->hw_bind_tex(ctx, GL_TEXTURE_2D, victim->id);
        st->unit_tex_id[unit] = victim->id;
        st->unit_is_rect[unit] = 0;
        demote_twiddled_iosurf_to_rect(st, ctx, unit, victim);
        evicted_any = 1;
    }
    if (evicted_any) {
        st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, 0);
        st->unit_tex_id[unit] = keep_tex_id;
        st->unit_is_rect[unit] = saved_rect;
        st->hw_bind_tex(ctx, saved_rect ? GL_TEXTURE_RECTANGLE_EXT : GL_TEXTURE_2D, keep_tex_id);
    }
    return (gTwidTotalBytes + need_bytes <= N31_TWID_BUDGET_BYTES) ? 1 : 0;
}

/* Promote a genuinely static (unchanged for >=3 frames) BGRA/L565 IOSurface from linear
 * GL_TEXTURE_RECTANGLE_EXT to hardware-native Morton-twiddled GL_TEXTURE_2D.
 * Rate-limited to at most 1 promotion per frame so scrolling/push/pop stay 0ms CPU! */
static int promote_rect_iosurf_to_twiddled(N31GL2Ctx *st, void *ctx, uint32_t unit, N31IosurfTex *rt) {
    if (!rt || !rt->is_rect || !rt->iosurf_ref || rt->never_twid) return 0;
    ensure_iosurf_syms();
    if (!gFnIOSurfGetFmt || !gFnIOSurfGetW || !gFnIOSurfGetH ||
        !gFnIOSurfGetBPR || !gFnIOSurfGetBase || !gFnIOSurfGetSeed)
        return 0;

    void *surface = rt->iosurf_ref;
    uint32_t tex_id = rt->id;
    uint32_t fmt = gFnIOSurfGetFmt(surface);
    int is_565 = (fmt == 0x4c353635u /* 'L565' */);
    size_t w = gFnIOSurfGetW(surface);
    size_t h = gFnIOSurfGetH(surface);
    size_t bpr = gFnIOSurfGetBPR(surface);
    if ((fmt != 0x42475241u /* 'BGRA' */ && !is_565) || !w || !h || w > 1024u || h > 1024u) {
        rt->never_twid = 1;
        return 0;
    }

    uint32_t pot_w = next_pow2((uint32_t)w);
    uint32_t pot_h = next_pow2((uint32_t)h);
    uint32_t bpp = is_565 ? 2u : 4u;
    uint32_t twid_bytes = pot_w * pot_h * bpp;
    if (twid_bytes > 1024u * 1024u) {
        rt->never_twid = 1;
        return 0;
    }

    if (gTwidTotalBytes + twid_bytes > N31_TWID_BUDGET_BYTES) {
        if (!evict_lru_twiddled_iosurf(st, ctx, unit, tex_id, twid_bytes))
            return 0;
    }

    if (gFnIOSurfLock) gFnIOSurfLock(surface, 1u /* kIOSurfaceLockReadOnly */, NULL);
    const uint8_t *src = (const uint8_t *)gFnIOSurfGetBase(surface);
    if (!src) {
        if (gFnIOSurfUnlock) gFnIOSurfUnlock(surface, 1u, NULL);
        return 0;
    }

    void **slotrect = (void **)((uint8_t *)ctx + unit * 8 + 0x4c4);
    void *texObj = *slotrect;
    if (st->unit_is_rect[unit]) {
        st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, 0);
        if (texObj) *(uint32_t *)((uint8_t *)texObj + 0x1fc) = 0;
        st->hw_bind_tex(ctx, GL_TEXTURE_2D, tex_id);
        st->unit_is_rect[unit] = 0;
    }

    /* Detach iosurf_ref from slot across gl2_tex_image_2d so record_tex_meta/remove_iosurf_tex
     * never CFRelease()s our live surface reference mid-promotion! */
    uint8_t prev_demotions = rt->demotions;
    rt->iosurf_ref = NULL;

    uint32_t saved_cat = st->client_active_tex;
    int saved_align = st->unpack_alignment;
    int saved_rowlen = st->unpack_row_length;
    int saved_rowbytes = st->unpack_row_bytes;
    st->client_active_tex = GL_TEXTURE0 + unit;
    st->unpack_alignment = 1;
    st->unpack_row_length = 0;
    st->unpack_row_bytes = (int)bpr;

    uint32_t gl_ifmt = is_565 ? 0x1907u /* GL_RGB */ : 0x1908u /* GL_RGBA */;
    uint32_t gl_fmt  = is_565 ? 0x1907u /* GL_RGB */ : 0x80E1u /* GL_BGRA_EXT */;
    uint32_t gl_type = is_565 ? 0x8363u /* GL_UNSIGNED_SHORT_5_6_5 */ : 0x1401u /* GL_UNSIGNED_BYTE */;

    gl2_tex_image_2d(ctx, GL_TEXTURE_2D, 0, (int)gl_ifmt, (int)w, (int)h, 0, gl_fmt, gl_type, src);

    st->client_active_tex = saved_cat;
    st->unpack_alignment = saved_align;
    st->unpack_row_length = saved_rowlen;
    st->unpack_row_bytes = saved_rowbytes;
    if (gFnIOSurfUnlock) gFnIOSurfUnlock(surface, 1u, NULL);
    /* Read seed AFTER IOSurfaceUnlock() — iOS 6 IOSurfaceUnlock bumps the seed! */
    uint32_t seed = gFnIOSurfGetSeed(surface);

    N31IosurfTex *slot = record_tex_meta(tex_id, (uint32_t)w, (uint32_t)h, pot_w, pot_h, 0);
    if (slot) {
        slot->iosurf_ref = surface;
        slot->iosurf_seed = seed;
        slot->twid_bytes = twid_bytes;
        slot->is_565 = (uint8_t)is_565;
        slot->static_frames = 4;
        slot->never_twid = 0;
        slot->demotions = prev_demotions;
        slot->last_frame = gGl2FrameSeq;
        slot->seed_check_frame = gGl2FrameSeq;
        gTwidTotalBytes += twid_bytes;
    } else if (gFnCFRelease) {
        gFnCFRelease(surface);
    }
    return 1;
}

static void demote_twiddled_iosurf_to_rect(N31GL2Ctx *st, void *ctx, uint32_t unit, N31IosurfTex *rt) {
    if (!rt || !rt->iosurf_ref) return;
    void **slot2d = (void **)((uint8_t *)ctx + unit * 8 + 0x4c0);
    void *texObj = *slot2d;
    void *surf = rt->iosurf_ref;
    if (rt->twid_bytes) {
        if (gTwidTotalBytes >= rt->twid_bytes) gTwidTotalBytes -= rt->twid_bytes;
        else gTwidTotalBytes = 0;
        rt->twid_bytes = 0;
    }
    if (texObj && gHwAttachImg) {
        st->hw_bind_tex(ctx, GL_TEXTURE_2D, 0);
        *(uint32_t *)((uint8_t *)texObj + 0x1fc) = 1;
        st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, rt->id);
        st->unit_is_rect[unit] = 1;
        if (gHwAttachImg(ctx, GL_TEXTURE_RECTANGLE_EXT, surf)) {
            uint32_t w  = *(const uint32_t *)((const uint8_t *)texObj + 0x44);
            uint32_t h  = *(const uint32_t *)((const uint8_t *)texObj + 0x48);
            uint32_t lw = *(const uint32_t *)((const uint8_t *)texObj + 0x50);
            uint32_t lh = *(const uint32_t *)((const uint8_t *)texObj + 0x54);
            uint32_t pot_w = (lw <= 12) ? (1u << lw) : w;
            uint32_t pot_h = (lh <= 12) ? (1u << lh) : h;
            rt->w = (float)(w ? w : 1);
            rt->h = (float)(h ? h : 1);
            rt->pot_w = (float)(pot_w ? pot_w : 1);
            rt->pot_h = (float)(pot_h ? pot_h : 1);
            rt->is_rect = 1;
        }
    }
    /* If evicted by LRU (not mutated), keep iosurf_ref with static_frames=0 so it can
     * re-promote if that screen becomes active again; if mutated/FBO, release immediately. */
    if (rt->never_twid) {
        rt->iosurf_ref = NULL;
        if (gFnCFRelease) gFnCFRelease(surf);
    } else {
        rt->static_frames = 0;
        rt->iosurf_seed = gFnIOSurfGetSeed ? gFnIOSurfGetSeed(surf) : 0u;
    }
}

/* Deferred static-only Morton promotion & 5 ns seed-sync before drawing an IOSurface:
 *  - Dynamic/scrolling cells stay 0.00 ms zero-copy GL_TEXTURE_RECTANGLE_EXT!
 *  - Surfaces unchanged for 3+ frames promote at most 1 per frame to Morton GL_TEXTURE_2D!
 *  - Any post-promotion mutation immediately demotes to zero-copy RECT (never re-twiddles). */
static void sync_twiddled_iosurf_if_dirty(N31GL2Ctx *st, void *ctx, uint32_t unit, N31IosurfTex *rt) {
    if (!rt || !rt->iosurf_ref || !gFnIOSurfGetSeed) return;
    if (rt->is_rect) {
        if (rt->never_twid) return;
        if (rt->seed_check_frame == gGl2FrameSeq) return;
        rt->seed_check_frame = gGl2FrameSeq;
        uint32_t cur_seed = gFnIOSurfGetSeed(rt->iosurf_ref);
        if (cur_seed != rt->iosurf_seed) {
            rt->iosurf_seed = cur_seed;
            rt->static_frames = 0;
            return;
        }
        uint8_t min_static = (rt->w * rt->h > 32768.0f) ? 10u : 6u;
        if (rt->static_frames < min_static) {
            rt->static_frames++;
            return;
        }
        if (st->promoted_this_frame >= 1u) return;
        if (promote_rect_iosurf_to_twiddled(st, ctx, unit, rt)) {
            st->promoted_this_frame += 1u;
        }
        return;
    }
    uint32_t cur_seed = gFnIOSurfGetSeed(rt->iosurf_ref);
    if (cur_seed == rt->iosurf_seed) return;
    /* Mutated after promotion: immediately demote to zero-copy RECT (0ms CPU!).
     * Only permanently ban after >=3 mutations so 1-time boot/layout updates re-promote! */
    rt->demotions++;
    if (rt->demotions >= 3u)
        rt->never_twid = 1;
    demote_twiddled_iosurf_to_rect(st, ctx, unit, rt);
}

static int upload_iosurface_sw_rgba(void *ctx, N31GL2Ctx *st, uint32_t unit,
                                    void *texObj, uint32_t tex_id, void *surface) {
    ensure_iosurf_syms();
    if (!gFnIOSurfGetFmt || !gFnIOSurfGetW || !gFnIOSurfGetH ||
        !gFnIOSurfGetBPR || !gFnIOSurfGetBase)
        return 0;

    uint32_t fmt = gFnIOSurfGetFmt(surface);
    size_t w = gFnIOSurfGetW(surface);
    size_t h = gFnIOSurfGetH(surface);
    size_t bpr = gFnIOSurfGetBPR(surface);
    if (!w || !h || w > 2048 || h > 2048)
        return 0;
    if (fmt != 0x4c413838u /* 'LA88' */ &&
        fmt != 0x4c413038u /* 'LA08' */ &&
        fmt != 0x4c303038u /* 'L008' */ &&
        fmt != 0x41303038u /* 'A008' */ &&
        fmt != 0x32433038u /* '2C08' */ &&
        fmt != 0x42475241u /* 'BGRA' */)
        return 0;

    if (gFnIOSurfLock) gFnIOSurfLock(surface, 1u /* kIOSurfaceLockReadOnly */, NULL);
    const uint8_t *src = (const uint8_t *)gFnIOSurfGetBase(surface);
    if (!src) {
        if (gFnIOSurfUnlock) gFnIOSurfUnlock(surface, 1u, NULL);
        return 0;
    }

    uint8_t *rgba = (uint8_t *)malloc(w * h * 4u);
    if (!rgba) {
        if (gFnIOSurfUnlock) gFnIOSurfUnlock(surface, 1u, NULL);
        return 0;
    }

    for (size_t y = 0; y < h; y++) {
        const uint8_t *srow = src + y * bpr;
        uint8_t *drow = rgba + y * w * 4u;
        if (fmt == 0x4c413838u || fmt == 0x4c413038u || fmt == 0x32433038u) {
            for (size_t x = 0; x < w; x++) {
                uint8_t l = srow[x * 2u];
                uint8_t a = srow[x * 2u + 1u];
                drow[x * 4u + 0u] = l;
                drow[x * 4u + 1u] = l;
                drow[x * 4u + 2u] = l;
                drow[x * 4u + 3u] = a;
            }
        } else if (fmt == 0x4c303038u) {
            for (size_t x = 0; x < w; x++) {
                uint8_t l = srow[x];
                drow[x * 4u + 0u] = l;
                drow[x * 4u + 1u] = l;
                drow[x * 4u + 2u] = l;
                drow[x * 4u + 3u] = 0xffu;
            }
        } else if (fmt == 0x41303038u) {
            for (size_t x = 0; x < w; x++) {
                drow[x * 4u + 0u] = 0xffu;
                drow[x * 4u + 1u] = 0xffu;
                drow[x * 4u + 2u] = 0xffu;
                drow[x * 4u + 3u] = srow[x];
            }
        } else { /* 'BGRA' */
            for (size_t x = 0; x < w; x++) {
                drow[x * 4u + 0u] = srow[x * 4u + 2u];
                drow[x * 4u + 1u] = srow[x * 4u + 1u];
                drow[x * 4u + 2u] = srow[x * 4u + 0u];
                drow[x * 4u + 3u] = srow[x * 4u + 3u];
            }
        }
    }
    if (gFnIOSurfUnlock) gFnIOSurfUnlock(surface, 1u, NULL);

    /* Migrate texObj back to GL_TEXTURE_2D so gl2_tex_image_2d pads NPOT and records UV scale */
    if (st->unit_is_rect[unit]) {
        st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, 0);
        *(uint32_t *)((uint8_t *)texObj + 0x1fc) = 0;
        st->hw_bind_tex(ctx, GL_TEXTURE_2D, tex_id);
        st->unit_is_rect[unit] = 0;
    }

    int saved_align = st->unpack_alignment;
    int saved_rowlen = st->unpack_row_length;
    int saved_rowbytes = st->unpack_row_bytes;
    st->unpack_alignment = 1;
    st->unpack_row_length = 0;
    st->unpack_row_bytes = 0;
    gl2_tex_image_2d(ctx, GL_TEXTURE_2D, 0, 0x1908 /* GL_RGBA */, (int)w, (int)h, 0,
                     0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, rgba);
    st->unpack_alignment = saved_align;
    st->unpack_row_length = saved_rowlen;
    st->unpack_row_bytes = saved_rowbytes;
    free(rgba);
    return 1;
}

static int wrap_attach_img(void *ctx, uint32_t target, void *surface) {
    int r = 0;
    N31GL2Ctx *st = find_ctx(ctx);
    if (target == GL_TEXTURE_2D && st != NULL && gHwAttachImg) {
        /* MBXGLEngine_hw _GLESBindCoreSurface & _TextureMakeResident require the texture
         * object to have target_kind == 1 (GL_TEXTURE_RECTANGLE_EXT) at texObj+0x1fc and
         * be properly bound ONLY in slotrect (unbind from slot2d first so _FreeTexture
         * never double-frees texObj!). */
        uint32_t unit = *(const uint32_t *)((const uint8_t *)ctx + 0x364);
        if (unit < 2) {
            void **slot2d   = (void **)((uint8_t *)ctx + unit * 8 + 0x4c0);
            void **slotrect = (void **)((uint8_t *)ctx + unit * 8 + 0x4c4);
            void *texObj = st->unit_is_rect[unit] ? *slotrect : *slot2d;
            uint32_t tex_id = st->unit_tex_id[unit];
            if (texObj && tex_id != 0) {
                static int s_twid_en = -1;
                if (s_twid_en < 0) {
                    const char *e = getenv("CA_DISABLE_DIRTY_REGIONS");
                    static const char *(*fn_getprogname)(void) = NULL;
                    if (!fn_getprogname) fn_getprogname = (const char *(*)(void))dlsym((void *)(intptr_t)-2, "getprogname");
                    const char *pn = fn_getprogname ? fn_getprogname() : NULL;
                    int is_bb = (pn && (strncmp(pn, "backboardd", 10) == 0));
                    int is_sb_pre6 = 0;
                    if (pn && strncmp(pn, "SpringBoard", 11) == 0) {
                        int fd = open("/usr/libexec/backboardd", 0);
                        if (fd >= 0) close(fd);
                        else is_sb_pre6 = 1;
                    }
                    s_twid_en = (e && e[0] == '1' && (is_bb || is_sb_pre6)) ? 1 : 0;
                }
                if (surface == NULL) {
                    N31IosurfTex *rt = find_iosurf_tex(tex_id);
                    int was_rect = (rt ? rt->is_rect : st->unit_is_rect[unit]);
                    remove_iosurf_tex(tex_id);
                    if (!was_rect) return 1;
                    return gHwAttachImg(ctx, GL_TEXTURE_RECTANGLE_EXT, NULL);
                }
                if (!st->unit_is_rect[unit]) {
                    /* Cleanly migrate texObj from GL_TEXTURE_2D binding to GL_TEXTURE_RECTANGLE_EXT */
                    st->hw_bind_tex(ctx, GL_TEXTURE_2D, 0);
                    *(uint32_t *)((uint8_t *)texObj + 0x1fc) = 1;
                    st->hw_bind_tex(ctx, GL_TEXTURE_RECTANGLE_EXT, tex_id);
                    st->unit_is_rect[unit] = 1;
                }
                r = gHwAttachImg(ctx, GL_TEXTURE_RECTANGLE_EXT, surface);
                if (r && surface != NULL) {
                    uint32_t w  = *(const uint32_t *)((const uint8_t *)texObj + 0x44);
                    uint32_t h  = *(const uint32_t *)((const uint8_t *)texObj + 0x48);
                    uint32_t lw = *(const uint32_t *)((const uint8_t *)texObj + 0x50);
                    uint32_t lh = *(const uint32_t *)((const uint8_t *)texObj + 0x54);
                    uint32_t pot_w = (lw <= 12) ? (1u << lw) : w;
                    uint32_t pot_h = (lh <= 12) ? (1u << lh) : h;
                    N31IosurfTex *slot = record_tex_meta(tex_id, w, h, pot_w, pot_h, 1);
                    if (slot && s_twid_en) {
                        ensure_iosurf_syms();
                        uint32_t sid = gFnIOSurfGetID ? gFnIOSurfGetID(surface) : 0u;
                        uint32_t fmt = gFnIOSurfGetFmt ? gFnIOSurfGetFmt(surface) : 0u;
                        int is_565 = (fmt == 0x4c353635u);
                        uint32_t bpp = is_565 ? 2u : 4u;
                        uint32_t tbytes = next_pow2(w) * next_pow2(h) * bpp;
                        if (sid > 1u && (fmt == 0x42475241u || is_565) &&
                            w > 0u && h > 0u && (w * h >= 4096u) &&
                            w <= 1024u && h <= 1024u && tbytes <= 1024u * 1024u &&
                            gFnCFRetain && gFnCFRelease && gFnIOSurfGetSeed) {
                            slot->iosurf_ref = gFnCFRetain(surface);
                            slot->iosurf_seed = gFnIOSurfGetSeed(surface);
                            slot->static_frames = 0;
                            slot->never_twid = 0;
                            slot->is_565 = (uint8_t)is_565;
                            slot->seed_check_frame = gGl2FrameSeq;
                        } else {
                            slot->never_twid = 1;
                        }
                    }
                    return r;
                }
                if (!r && surface != NULL) {
                    /* Fallback for non-BGRA IOSurfaces (iOS 8+ 'LA88' icon labels, 'L008', 'A008') */
                    r = upload_iosurface_sw_rgba(ctx, st, unit, texObj, tex_id, surface);
                }
                return r;
            }
        }
    } else if (gHwAttachImg) {
        r = gHwAttachImg(ctx, target, surface);
    }
    return r;
}

static void patch_dispatch_table(void **d) {
    if (!d) return;
    d[SLOT_CREATE_SHADER]     = (void *)gl2_create_shader;
    d[SLOT_SHADER_SOURCE]     = (void *)gl2_shader_source;
    d[SLOT_COMPILE_SHADER]    = (void *)gl2_compile_shader;
    d[SLOT_DELETE_OBJECT]     = (void *)gl2_delete_object;
    d[SLOT_CREATE_PROGRAM]    = (void *)gl2_create_program;
    d[SLOT_ATTACH_SHADER]     = (void *)gl2_attach_shader;
    d[SLOT_BIND_ATTRIB_LOC]   = (void *)gl2_bind_attrib_location;
    d[SLOT_GET_ATTRIB_LOC]    = (void *)gl2_get_attrib_location;
    d[SLOT_GET_ACTIVE_ATTRIB] = (void *)gl2_get_active_attrib;
    d[SLOT_GET_ACTIVE_UNIFORM] = (void *)gl2_get_active_uniform;
    d[SLOT_LINK_PROGRAM]      = (void *)gl2_link_program;
    d[SLOT_USE_PROGRAM]       = (void *)gl2_use_program;
    d[SLOT_GET_SHADERIV]      = (void *)gl2_get_shaderiv;
    d[SLOT_GET_PROGRAMIV]     = (void *)gl2_get_programiv;
    d[SLOT_GET_SHADER_LOG]    = (void *)gl2_get_info_log;
    d[SLOT_GET_PROGRAM_LOG]   = (void *)gl2_get_info_log;
    d[SLOT_GET_UNIFORM_LOC]   = (void *)gl2_get_uniform_location;
    d[SLOT_UNIFORM_1I]        = (void *)gl2_uniform1i;
    d[SLOT_UNIFORM_1F]        = (void *)gl2_uniform1f;
    d[SLOT_UNIFORM_2F]        = (void *)gl2_uniform2f;
    d[SLOT_UNIFORM_3F]        = (void *)gl2_uniform3f;
    d[SLOT_UNIFORM_4F]        = (void *)gl2_uniform4f;
    d[SLOT_UNIFORM_1FV]       = (void *)gl2_uniform1fv;
    d[SLOT_UNIFORM_2FV]       = (void *)gl2_uniform2fv;
    d[SLOT_UNIFORM_3FV]       = (void *)gl2_uniform3fv;
    d[SLOT_UNIFORM_4FV]       = (void *)gl2_uniform4fv;
    d[SLOT_UNIFORM_1IV]       = (void *)gl2_uniform1iv;
    d[SLOT_UNIFORM_MAT3FV]    = (void *)gl2_uniform_matrix3fv;
    d[SLOT_UNIFORM_MAT4FV]    = (void *)gl2_uniform_matrix4fv;
    d[SLOT_ENABLE_VAA]        = (void *)gl2_enable_vaa;
    d[SLOT_DISABLE_VAA]       = (void *)gl2_disable_vaa;
    d[SLOT_VERTEX_ATTRIB_PTR] = (void *)gl2_vertex_attrib_ptr;
    d[SLOT_VERTEX_ATTRIB_4F]  = (void *)gl2_vertex_attrib_4f;
    d[SLOT_VERTEX_ATTRIB_4FV] = (void *)gl2_vertex_attrib_4fv;
    d[SLOT_ACTIVE_TEXTURE]    = (void *)gl2_active_texture;
    d[SLOT_BIND_TEXTURE]      = (void *)gl2_bind_texture;
    d[SLOT_DELETE_TEXTURES]   = (void *)gl2_delete_textures;
    d[SLOT_TEX_PARAMI]        = (void *)gl2_tex_parami;
    d[SLOT_TEX_PARAMF]        = (void *)gl2_tex_paramf;
    d[SLOT_TEX_PARAMIV]       = (void *)gl2_tex_paramiv;
    d[SLOT_TEX_PARAMFV]       = (void *)gl2_tex_paramfv;
    d[SLOT_PIXEL_STOREI]      = (void *)gl2_pixel_storei;
    d[SLOT_TEX_IMAGE_2D]      = (void *)gl2_tex_image_2d;
    d[SLOT_TEX_SUB_IMAGE_2D]  = (void *)gl2_tex_sub_image_2d;
    d[SLOT_BIND_FRAMEBUFFER]  = (void *)gl2_bind_fb;
    d[SLOT_FRAMEBUFFER_TEX2D] = (void *)gl2_fb_tex2d;
    d[SLOT_BIND_BUFFER]       = (void *)gl2_bind_buffer;
    d[SLOT_DELETE_BUFFERS]    = (void *)gl2_delete_buffers;
    d[SLOT_BUFFER_DATA]       = (void *)gl2_buffer_data;
    d[SLOT_BUFFER_SUB_DATA]   = (void *)gl2_buffer_sub_data;
    d[SLOT_UNMAP_BUFFER_OES]  = (void *)gl2_unmap_buffer;
    d[SLOT_DRAW_ARRAYS]       = (void *)gl2_draw_arrays;
    d[SLOT_DRAW_ELEMENTS]     = (void *)gl2_draw_elements;
    d[SLOT_GET_STRING]        = (void *)gl2_get_string;
    d[SLOT_GET_INTEGERV]      = (void *)gl2_get_integerv;
    d[SLOT_FB_PARAM_APPLE]    = (void *)gl2_fb_param_apple;
    d[SLOT_FINISH]            = (void *)gl2_finish;
    d[SLOT_FLUSH]             = (void *)gl2_flush;
    d[SLOT_CLEAR]             = (void *)gl2_clear;
    d[SLOT_SCISSOR]           = (void *)gl2_scissor;
    d[SLOT_VIEWPORT]          = (void *)gl2_viewport;
    d[SLOT_FINISH_OBJECT_APPLE] = (void *)gl2_finish_object_apple;
    if (!d[SLOT_BLEND_EQUATION])
        d[SLOT_BLEND_EQUATION] = (void *)gl2_noop_2;
    if (!d[SLOT_BLEND_EQ_SEPARATE])
        d[SLOT_BLEND_EQ_SEPARATE] = (void *)gl2_noop_3;
    d[SLOT_ENABLE]            = (void *)gl2_enable;
    d[SLOT_DISABLE]           = (void *)gl2_disable;
    d[SLOT_BLEND_FUNC]        = (void *)gl2_blend_func;
    d[SLOT_BLEND_FUNC_SEPARATE] = (void *)gl2_blend_func_separate;
}

static void gli_klog(const char *msg);

static int wrap_create_context_ex(void *sg, void **disp, void **disp2, void **ctx_out, uint32_t explicit_api) {
    if (!gHwCreateCtx) return 0;
    int ok = gHwCreateCtx(sg, disp, disp2, ctx_out);
    if (!ok || !ctx_out || !*ctx_out || !disp)
        return ok;

    /* EAGLContext._private layout:
     *   iOS 4.3.5: +0x08 = api, +0x0c = ctx, +0x10 = disp (api at disp - 0x08)
     *   iOS 5.1+:  +0x08 = api, +0x0c = 0/flag, +0x10 = ctx, +0x14 = disp (api at disp - 0x0c) */
    uint32_t api = explicit_api;
    if (api != 1 && api != 2) {
        api = *(const uint32_t *)((const uint8_t *)disp - 0x08);
        if (api != 1 && api != 2)
            api = *(const uint32_t *)((const uint8_t *)disp - 0x0c);
    }
    if (api != 2) {
        char buf[96];
        snprintf(buf, sizeof(buf), "N31GLES2: passthrough api=%u (-8=%u -c=%u)\n",
                 api,
                 *(const uint32_t *)((const uint8_t *)disp - 0x08),
                 *(const uint32_t *)((const uint8_t *)disp - 0x0c));
        gli_klog(buf);
        return ok;
    }

    N31GL2Ctx *st = (N31GL2Ctx *)calloc(1, sizeof(N31GL2Ctx));
    if (!st) return ok;

    st->hw_ctx               = *ctx_out;
    st->hw_active_tex        = (fn_active_tex_t)disp[SLOT_ACTIVE_TEXTURE];
    st->hw_client_active_tex = (fn_active_tex_t)disp[SLOT_CLIENT_ACTIVE_TEXTURE];
    st->hw_enable            = (fn_enable_t)disp[SLOT_ENABLE];
    st->hw_disable           = (fn_enable_t)disp[SLOT_DISABLE];
    st->hw_enable_cs         = (fn_enable_t)disp[SLOT_ENABLE_CLIENT_STATE];
    st->hw_disable_cs        = (fn_enable_t)disp[SLOT_DISABLE_CLIENT_STATE];
    st->hw_matrix_mode       = (fn_matrix_mode_t)disp[SLOT_MATRIX_MODE];
    st->hw_load_matrixf      = (fn_load_mat_t)disp[SLOT_LOAD_MATRIXF];
    st->hw_load_identity     = (fn_load_id_t)disp[SLOT_LOAD_IDENTITY];
    st->hw_vertex_ptr        = (fn_vptr_t)disp[SLOT_VERTEX_POINTER];
    st->hw_texcoord_ptr      = (fn_vptr_t)disp[SLOT_TEXCOORD_POINTER];
    st->hw_color_ptr         = (fn_vptr_t)disp[SLOT_COLOR_POINTER];
    st->hw_color4f           = (fn_color4f_t)disp[SLOT_COLOR4F];
    st->hw_texenvi           = (fn_texenvi_t)disp[SLOT_TEXENVI];
    st->hw_texenvfv          = (fn_texenvfv_t)disp[SLOT_TEXENVFV];
    st->hw_draw_arrays       = (fn_draw_arrays_t)disp[SLOT_DRAW_ARRAYS];
    st->hw_draw_elems        = (fn_draw_elems_t)disp[SLOT_DRAW_ELEMENTS];
    st->hw_get_string        = (fn_get_string_t)disp[SLOT_GET_STRING];
    st->hw_get_intv          = (fn_get_intv_t)disp[SLOT_GET_INTEGERV];
    st->hw_finish            = (fn_finish_t)disp[SLOT_FINISH];
    st->hw_flush             = (fn_finish_t)disp[SLOT_FLUSH];
    st->hw_clear             = (fn_clear_t)disp[SLOT_CLEAR];
    st->hw_scissor           = (fn_rect4i_t)disp[SLOT_SCISSOR];
    st->hw_viewport          = (fn_rect4i_t)disp[SLOT_VIEWPORT];
    st->hw_bind_buf          = (fn_bind_buf_t)disp[SLOT_BIND_BUFFER];
    st->hw_del_bufs          = (fn_del_tex_t)disp[SLOT_DELETE_BUFFERS];
    st->hw_buffer_data       = (fn_buffer_data_t)disp[SLOT_BUFFER_DATA];
    st->hw_buffer_sub_data   = (fn_buffer_sub_data_t)disp[SLOT_BUFFER_SUB_DATA];
    st->hw_unmap_buf         = (fn_unmap_buf_t)disp[SLOT_UNMAP_BUFFER_OES];
    st->hw_blend_func        = (fn_blend_func_t)disp[SLOT_BLEND_FUNC];
    st->hw_bind_tex          = (fn_bind_tex_t)disp[SLOT_BIND_TEXTURE];
    st->hw_del_tex           = (fn_del_tex_t)disp[SLOT_DELETE_TEXTURES];
    st->hw_tex_parami        = (fn_tex_parami_t)disp[SLOT_TEX_PARAMI];
    st->hw_tex_paramf        = (fn_tex_paramf_t)disp[SLOT_TEX_PARAMF];
    st->hw_tex_paramiv       = (fn_tex_paramiv_t)disp[SLOT_TEX_PARAMIV];
    st->hw_tex_paramfv       = (fn_tex_paramfv_t)disp[SLOT_TEX_PARAMFV];
    st->hw_pixel_storei      = (fn_pixel_storei_t)disp[SLOT_PIXEL_STOREI];
    st->hw_tex_image_2d      = (fn_tex_image_2d_t)disp[SLOT_TEX_IMAGE_2D];
    st->hw_tex_sub_image_2d  = (fn_tex_sub_image_2d_t)disp[SLOT_TEX_SUB_IMAGE_2D];
    st->hw_bind_fb           = (fn_bind_buf_t)disp[SLOT_BIND_FRAMEBUFFER];
    st->hw_fb_tex2d          = (fn_fb_tex2d_t)disp[SLOT_FRAMEBUFFER_TEX2D];
    st->hw_discard_fb        = (fn_discard_fb_t)disp[SLOT_DISCARD_FB_HW];
    st->unpack_alignment     = 4;
    st->unpack_row_length    = 0;
    st->client_active_tex    = GL_TEXTURE0;
    st->blend_enabled        = 0;
    st->blend_src            = GL_ONE;
    st->blend_dst            = GL_ZERO;

    for (int i = 0; i < MAX_ATTRIBS; i++) {
        st->attribs[i].const_val[0] = 1.0f;
        st->attribs[i].const_val[1] = 1.0f;
        st->attribs[i].const_val[2] = 1.0f;
        st->attribs[i].const_val[3] = 1.0f;
    }

    for (int i = 0; i < MAX_CTXS; i++) {
        if (!gCtxTable[i]) {
            gCtxTable[i] = st;
            gLastCtx = st;
            break;
        }
    }

    patch_dispatch_table(disp);
    if (disp2) patch_dispatch_table(disp2);
    {
        char buf[96];
        snprintf(buf, sizeof(buf), "N31GLES2: created GLES2-on-MBX HW context=%p (api=%u)\n", *ctx_out, api);
        gli_klog(buf);
    }
    return ok;
}

static int wrap_create_context(void *sg, void **disp, void **disp2, void **ctx_out) {
    return wrap_create_context_ex(sg, disp, disp2, ctx_out, 0);
}

static int wrap_destroy_context(void *ctx) {
    for (int i = 0; i < MAX_CTXS; i++) {
        if (gCtxTable[i] && gCtxTable[i]->hw_ctx == ctx) {
            if (gLastCtx == gCtxTable[i]) gLastCtx = NULL;
            free(gCtxTable[i]);
            gCtxTable[i] = NULL;
            break;
        }
    }
    return gHwDestroyCtx ? gHwDestroyCtx(ctx) : 1;
}

/* iOS 5.1+ added -[EAGLContext texImageIOSurface:target:internalFormat:width:height:format:type:plane:invert:]
 * without an MBXGLEngine branch (it unconditionally dereferences the SGX/GLEngine function table, which is
 * NULL when MBXGLEngine is active). Redirect it to -[EAGLContext attachImage:toCoreSurface:invertedRender:],
 * which calls our wrap_attach_img -> MBXGLEngine_hw GLESBindCoreSurface + GL_TEXTURE_RECTANGLE_EXT migration. */
typedef void *(*fn_objc_getClass_t)(const char *);
typedef void *(*fn_sel_registerName_t)(const char *);
typedef void *(*fn_class_getInstanceMethod_t)(void *, void *);
typedef void *(*fn_method_setImplementation_t)(void *, void *);
typedef int (*fn_objc_msgSend_attach_t)(void *, void *, uint32_t, void *, int);

static void *gSelAttachImage = NULL;
static fn_objc_msgSend_attach_t gObjcMsgSendAttach = NULL;

static int n31_eagl_texImageIOSurface(void *self, void *cmd,
                                      void *surface, uint32_t target,
                                      uint32_t internalFormat,
                                      uint32_t width, uint32_t height,
                                      uint32_t format, uint32_t type,
                                      uint32_t plane, int invert) {
    (void)cmd; (void)internalFormat; (void)width; (void)height;
    (void)format; (void)type; (void)plane;
    if (!gObjcMsgSendAttach || !gSelAttachImage)
        return 0;
    int r = gObjcMsgSendAttach(self, gSelAttachImage, target, surface, invert);
    if (!r || (format != 0x80E1 && format != 0x1908)) {
        static int ti_logs = 0;
        if (ti_logs++ < 16) {
            printf("N31GLES2 texImageIOSurface r=%d surf=%p %ux%u ifmt=0x%x fmt=0x%x type=0x%x\n",
                   r, surface, width, height, internalFormat, format, type);
        }
    }
    return r;
}

static void hook_eagl_tex_image_iosurface(void) {
    void *rtld_default = (void *)(intptr_t)-2;
    fn_objc_getClass_t p_getClass = (fn_objc_getClass_t)dlsym(rtld_default, "objc_getClass");
    fn_sel_registerName_t p_selReg = (fn_sel_registerName_t)dlsym(rtld_default, "sel_registerName");
    fn_class_getInstanceMethod_t p_getMeth = (fn_class_getInstanceMethod_t)dlsym(rtld_default, "class_getInstanceMethod");
    fn_method_setImplementation_t p_setImp = (fn_method_setImplementation_t)dlsym(rtld_default, "method_setImplementation");
    gObjcMsgSendAttach = (fn_objc_msgSend_attach_t)dlsym(rtld_default, "objc_msgSend");
    if (!p_getClass || !p_selReg || !p_getMeth || !p_setImp || !gObjcMsgSendAttach)
        return;
    void *cls = p_getClass("EAGLContext");
    if (!cls) return;
    void *selTex = p_selReg("texImageIOSurface:target:internalFormat:width:height:format:type:plane:invert:");
    gSelAttachImage = p_selReg("attachImage:toCoreSurface:invertedRender:");
    if (!selTex || !gSelAttachImage) return;
    void *meth = p_getMeth(cls, selTex);
    if (meth)
        p_setImp(meth, (void *)n31_eagl_texImageIOSurface);
}

__attribute__((visibility("default")))
void *GLESGetEGLInterface(void);

static int ensure_hw_loaded(int do_eagl_hook) {
    static int inited = 0;
    if (!inited) {
        void *h = dlopen("/System/Library/Frameworks/OpenGLES.framework/MBXGLEngine.bundle/MBXGLEngine_hw", 2 | 4);
        if (!h) {
            printf("N31GLES2: dlopen MBXGLEngine_hw failed\n");
            return 0;
        }
        void *(*fn)(void) = (void *(*)(void))dlsym(h, "GLESGetEGLInterface");
        if (!fn || fn == GLESGetEGLInterface) return 0;
        const uint32_t *hw = (const uint32_t *)fn();
        if (!hw) return 0;
        memcpy(gWrapEgl, hw, sizeof(gWrapEgl));
        gHwCreateSG    = (fn_create_sg_t)(uintptr_t)hw[0];
        gHwDestroySG   = (fn_destroy_sg_t)(uintptr_t)hw[1];
        gHwCreateCtx   = (fn_create_ctx_t)(uintptr_t)hw[2];
        gHwDestroyCtx  = (fn_destroy_ctx_t)(uintptr_t)hw[3];
        gHwAttachImg   = (fn_attach_img_t)(uintptr_t)hw[4];
        gHwBindView    = (fn_bind_view_t)(uintptr_t)hw[5];
        gHwPresentView = (fn_present_view_t)(uintptr_t)hw[7];
        gWrapEgl[2]    = (uint32_t)(uintptr_t)wrap_create_context;
        gWrapEgl[3]    = (uint32_t)(uintptr_t)wrap_destroy_context;
        gWrapEgl[4]    = (uint32_t)(uintptr_t)wrap_attach_img;
        if (do_eagl_hook)
            hook_eagl_tex_image_iosurface();
        inited = 1;
    }
    return 1;
}

__attribute__((visibility("default")))
void *GLESGetEGLInterface(void) {
    if (!ensure_hw_loaded(1)) return NULL;
    return gWrapEgl;
}

/* ============================================================================
 * GLI Adapter for iOS 6.1.6 / iOS 7.1.2 OpenGLES.framework
 *
 * iOS 6+ removed MBXGLEngine.bundle support from OpenGLES.framework and loads
 * "/GLEngine.bundle/GLEngine" (patched to "/MBXGLEngine.bundle/MBXGL"),
 * calling gliInitializeLibrary + 17 gli* entry points. We bridge them cleanly
 * to MBXGLEngine_hw + our GLES2-on-MBX dispatch wrapper above.
 * ============================================================================ */

typedef struct {
    void *ctx;
    void *shared_key;
    void *sg;
} GliCtxRec;

typedef struct {
    void     *next;
    uint32_t  renderer_id;
    uint8_t   flags0;
    uint8_t   flags1; /* bit 0 checked by EAGLSharegroup initWithAPI: */
    uint8_t   pad[2];
    uint32_t  extra[12];
} GliPixelFormat;

static GliCtxRec      gGliCtxs[MAX_CTXS];
static GliPixelFormat gGliPFNode = { NULL, 0x00020200u, 0, 1, {0, 0}, {0} };
static GliPixelFormat gGliPFHead = { &gGliPFNode, 0x00020200u, 0, 1, {0, 0}, {0} };

typedef void *(*fn_iosurf_lookup_t)(uint32_t csid);
typedef void  (*fn_cf_release_t)(void *cf);
static fn_iosurf_lookup_t gFnIOSurfaceLookup = NULL;

static void *gli_find_sg(void *shared_key) {
    if (!shared_key) return NULL;
    for (int i = 0; i < MAX_CTXS; i++) {
        if (gGliCtxs[i].ctx && (gGliCtxs[i].shared_key == shared_key || gGliCtxs[i].ctx == shared_key))
            return gGliCtxs[i].sg;
    }
    return NULL;
}

static void gli_track_ctx(void *ctx, void *shared_key, void *sg) {
    for (int i = 0; i < MAX_CTXS; i++) {
        if (!gGliCtxs[i].ctx) {
            gGliCtxs[i].ctx        = ctx;
            gGliCtxs[i].shared_key = shared_key;
            gGliCtxs[i].sg         = sg;
            return;
        }
    }
}

static void gli_untrack_ctx(void *ctx) {
    void *sg = NULL;
    for (int i = 0; i < MAX_CTXS; i++) {
        if (gGliCtxs[i].ctx == ctx) {
            sg = gGliCtxs[i].sg;
            gGliCtxs[i].ctx        = NULL;
            gGliCtxs[i].shared_key = NULL;
            gGliCtxs[i].sg         = NULL;
            break;
        }
    }
    if (!sg) return;
    for (int i = 0; i < MAX_CTXS; i++) {
        if (gGliCtxs[i].sg == sg) return; /* still shared */
    }
    if (gHwDestroySG)
        gHwDestroySG(sg);
}

extern int open(const char *path, int oflag, ...);
extern long write(int fd, const void *buf, size_t count);
extern int close(int fd);

static void gli_klog(const char *msg) {
    int fd = open("/dev/console", 1 /* O_WRONLY */);
    if (fd >= 0) {
        write(fd, msg, strlen(msg));
        close(fd);
    }
}

static int n31_gfx_create_sg(void *dev, void **sg_out, uint32_t ver) {
    (void)dev; (void)ver;
    static uint32_t dummy_sg = 0x4e333153u;
    if (sg_out) *sg_out = &dummy_sg;
    return 0;
}

static int n31_gfx_destroy_sg(void *sg) {
    (void)sg;
    return 0;
}

/* Decode Thumb-2 `movw r0, #lo; movt r0, #hi; add r0, pc; ldr r0, [r0, #off]` */
static void **decode_gfx_list_ptr(void *fn_sym) {
    if (!fn_sym) return NULL;
    uintptr_t addr = (uintptr_t)fn_sym & ~(uintptr_t)1;
    const uint16_t *h = (const uint16_t *)addr;
    /* Check movw r0 (h[0] & 0xfbf0 == 0xf240) and movt r0 (h[2] & 0xfbf0 == 0xf2c0)
     * and add r0, pc (h[4] == 0x4478) and ldr r0, [r0, #imm] ((h[5] & 0xf83f) == 0x6800) */
    if ((h[0] & 0xfbf0u) != 0xf240u || (h[2] & 0xfbf0u) != 0xf2c0u ||
        h[4] != 0x4478u || (h[5] & 0xf83fu) != 0x6800u) {
        return NULL;
    }
    uint32_t lo = ((uint32_t)(h[0] & 0x000fu) << 12) |
                  ((uint32_t)((h[0] >> 10) & 1u) << 11) |
                  ((uint32_t)((h[1] >> 12) & 7u) << 8) |
                  ((uint32_t)(h[1] & 0x00ffu));
    uint32_t hi = ((uint32_t)(h[2] & 0x000fu) << 12) |
                  ((uint32_t)((h[2] >> 10) & 1u) << 11) |
                  ((uint32_t)((h[3] >> 12) & 7u) << 8) |
                  ((uint32_t)(h[3] & 0x00ffu));
    uint32_t delta = (hi << 16) | lo;
    uint32_t off   = ((uint32_t)((h[5] >> 6) & 0x1fu)) * 4u;
    uintptr_t base = (addr + 12u) + delta;
    return (void **)(base + off);
}

static uint32_t gN31GfxPlugin[0x500 / 4];
static uint32_t gN31GfxDevice[32];
static void **gN31GfxPluginsSlot = NULL;
static void **gN31GfxDevicesSlot = NULL;

static void register_n31_gfx_plugin(void *rtld_default, uint32_t rid) {
    void **p_plugins = decode_gfx_list_ptr(dlsym(rtld_default, "gfxGetPlugins"));
    void **p_devices = decode_gfx_list_ptr(dlsym(rtld_default, "gfxGetDevices"));
    if (!p_plugins || !p_devices) {
        gli_klog("N31GLES2(GLI): could not decode gfxGetPlugins/gfxGetDevices\n");
        return;
    }
    gN31GfxPluginsSlot = p_plugins;
    gN31GfxDevicesSlot = p_devices;
    if (*p_plugins == (void *)gN31GfxPlugin && *p_devices == (void *)gN31GfxDevice &&
        gN31GfxPlugin[0x108 / 4] == (rid & 0x00ffff00u) &&
        gN31GfxPlugin[0x140 / 4] == (uint32_t)(uintptr_t)n31_gfx_create_sg &&
        gN31GfxPlugin[0x408 / 4] == (rid & 0x00ffff00u) &&
        gN31GfxPlugin[0x440 / 4] == (uint32_t)(uintptr_t)n31_gfx_create_sg)
        return; /* already populated in this load instance */
    memset(gN31GfxPlugin, 0, sizeof(gN31GfxPlugin));
    memset(gN31GfxDevice, 0, sizeof(gN31GfxDevice));
    /* iOS 7/8/9 libGFXShared plugin offsets (0x108 / 0x140 / 0x144) */
    gN31GfxPlugin[0x108 / 4] = rid & 0x00ffff00u;
    gN31GfxPlugin[0x140 / 4] = (uint32_t)(uintptr_t)n31_gfx_create_sg;
    gN31GfxPlugin[0x144 / 4] = (uint32_t)(uintptr_t)n31_gfx_destroy_sg;
    /* iOS 10 libGFXShared plugin offsets (+0x300: 0x408 / 0x440 / 0x444) */
    gN31GfxPlugin[0x408 / 4] = rid & 0x00ffff00u;
    gN31GfxPlugin[0x440 / 4] = (uint32_t)(uintptr_t)n31_gfx_create_sg;
    gN31GfxPlugin[0x444 / 4] = (uint32_t)(uintptr_t)n31_gfx_destroy_sg;
    gN31GfxDevice[0x008 / 4] = rid & ~0xffu;
    gN31GfxDevice[0x010 / 4] = (uint32_t)(uintptr_t)gN31GfxDevice;
    *p_plugins = (void *)gN31GfxPlugin;
    *p_devices = (void *)gN31GfxDevice;
    char buf[128];
    snprintf(buf, sizeof(buf), "N31GLES2(GLI): registered MBX plugin/dev rid=0x%x @ %p/%p\n",
             rid, (void *)p_plugins, (void *)p_devices);
    gli_klog(buf);
}

__attribute__((visibility("default")))
void gliInitializeLibrary(void *a0, void *a1, void *a2, void *a3, uint32_t flags) {
    void *rtld_default = (void *)(intptr_t)-2;
    ensure_hw_loaded(0);
    if (!gFnIOSurfaceLookup) {
        gFnIOSurfaceLookup = (fn_iosurf_lookup_t)dlsym(rtld_default, "IOSurfaceLookup");
        gFnCFRelease       = (fn_cf_release_t)dlsym(rtld_default, "CFRelease");
    }
    typedef void (*fn_gfx_init_t)(void *, void *, void *, void *, void *, void *, uint32_t);
    fn_gfx_init_t fn_gfx_init = (fn_gfx_init_t)dlsym(rtld_default, "gfxInitializeLibrary");
    if (fn_gfx_init) {
        fn_gfx_init(a0, a1, a2, NULL, NULL, a3, flags);
    }
    uint32_t *p_float_id = (uint32_t *)dlsym(rtld_default, "gfx_float_device_id");
    uint32_t rid = (p_float_id && *p_float_id) ? *p_float_id : 0x00020400u;
    gGliPFNode.renderer_id = rid;
    gGliPFHead.renderer_id = rid;
    register_n31_gfx_plugin(rtld_default, rid);
    char buf[128];
    snprintf(buf, sizeof(buf), "N31GLES2(GLI): init flags=0x%x gfx_init=%p rid=0x%x\n", flags, fn_gfx_init, rid);
    gli_klog(buf);
}

__attribute__((visibility("default")))
void gliTerminateLibrary(void) {
    if (gN31GfxPluginsSlot && *gN31GfxPluginsSlot == (void *)gN31GfxPlugin)
        *gN31GfxPluginsSlot = NULL;
    if (gN31GfxDevicesSlot && *gN31GfxDevicesSlot == (void *)gN31GfxDevice)
        *gN31GfxDevicesSlot = NULL;
}

__attribute__((visibility("default")))
int gliGetVersion(uint32_t *maj, uint32_t *min, uint32_t *pat) {
    if (maj) *maj = 1;
    if (min) *min = 0;
    if (pat) *pat = 0;
    return 1; /* non-zero = success */
}

__attribute__((visibility("default")))
int gliChoosePixelFormat(void **pf_out, const int32_t *attribs) {
    (void)attribs;
    if (pf_out) *pf_out = (void *)&gGliPFHead;
    return 0; /* kCGLNoError */
}

__attribute__((visibility("default")))
int gliDestroyPixelFormat(void *pf) { (void)pf; return 0; }

__attribute__((visibility("default")))
int gliQueryRendererInfo(void **info_out, const int32_t *attribs) {
    (void)attribs;
    if (info_out) *info_out = (void *)&gGliPFHead;
    return 0;
}

__attribute__((visibility("default")))
int gliDestroyRendererInfo(void *info) { (void)info; return 0; }

static int gl2_noop_ret0(void *ctx, ...) { (void)ctx; return 0; }
static void gl2_prog_u1i(void *ctx, uint32_t prog, int32_t loc, int32_t v0) { (void)prog; gl2_uniform1i(ctx, loc, v0); }
static void gl2_prog_u1f(void *ctx, uint32_t prog, int32_t loc, float v0) { (void)prog; gl2_uniform1f(ctx, loc, v0); }
static void gl2_prog_u2f(void *ctx, uint32_t prog, int32_t loc, float v0, float v1) { (void)prog; gl2_uniform2f(ctx, loc, v0, v1); }
static void gl2_prog_u1iv(void *ctx, uint32_t prog, int32_t loc, int32_t cnt, const int32_t *v) { (void)prog; gl2_uniform1iv(ctx, loc, cnt, v); }
static void gl2_prog_u1fv(void *ctx, uint32_t prog, int32_t loc, int32_t cnt, const float *v) { (void)prog; gl2_uniform1fv(ctx, loc, cnt, v); }
static void gl2_prog_u2fv(void *ctx, uint32_t prog, int32_t loc, int32_t cnt, const float *v) { (void)prog; gl2_uniform2fv(ctx, loc, cnt, v); }
static void gl2_prog_u3fv(void *ctx, uint32_t prog, int32_t loc, int32_t cnt, const float *v) { (void)prog; gl2_uniform3fv(ctx, loc, cnt, v); }
static void gl2_prog_u4fv(void *ctx, uint32_t prog, int32_t loc, int32_t cnt, const float *v) { (void)prog; gl2_uniform4fv(ctx, loc, cnt, v); }
static void gl2_prog_umat3(void *ctx, uint32_t prog, int32_t loc, int32_t cnt, uint8_t tr, const float *v) { (void)prog; gl2_uniform_matrix3fv(ctx, loc, cnt, tr, v); }
static void gl2_prog_umat4(void *ctx, uint32_t prog, int32_t loc, int32_t cnt, uint8_t tr, const float *v) { (void)prog; gl2_uniform_matrix4fv(ctx, loc, cnt, tr, v); }

__attribute__((visibility("default")))
int gliCreateContextWithShared(void **ctx_out, void *pf, void *shared_ctx,
                               void **disp, void **disp2, uint32_t flags) {
    (void)pf; (void)flags;
    if (!ensure_hw_loaded(0) || !gHwCreateSG || !ctx_out || !disp)
        return 10002; /* kCGLBadContext */
    void *sg = gli_find_sg(shared_ctx);
    int created_sg = 0;
    if (!sg) {
        if (!gHwCreateSG(&sg) || !sg) {
            printf("N31GLES2(GLI): GLESCreateSharegroup failed\n");
            return 10002;
        }
        created_sg = 1;
    }
    uint32_t api = *(const uint32_t *)((const uint8_t *)disp - 0x0c);
    if (api != 1 && api != 2) api = (flags == 8u) ? 2u : 0u;
    int ok = wrap_create_context_ex(sg, disp, disp2, ctx_out, api);
    if (!ok || !*ctx_out) {
        if (created_sg && gHwDestroySG) gHwDestroySG(sg);
        gli_klog("N31GLES2(GLI): wrap_create_context FAILED\n");
        return 10002;
    }
    if (ok && *ctx_out && api == 2) {
        static int is_ios7 = -1;
        if (is_ios7 < 0) {
            void *rtld_default = (void *)(intptr_t)-2;
            is_ios7 = (dlsym(rtld_default, "glInvalidateFramebuffer") != NULL) ? 1 : 0;
        }
        void **tables[2] = { disp, disp2 };
        for (int t = 0; t < 2; t++) {
            void **d = tables[t];
            if (!d) continue;
            if (is_ios7) {
                /* Wipe stale iOS 4.2.1 MBXGLEngine_hw GLES1 extension slots (755..1031)
                 * first so they can never collide with iOS 7-10 GLES2/3 dispatch indices! */
                { void *volatile *vd = (void *volatile *)d; for (int si = 755; si < 1032; si++) vd[si] = (void *)gl2_noop_ret0; }
                d[SLOT_BIND_VAO_IOS7]         = (void *)gl2_bind_vao;
                d[SLOT_DELETE_VAOS_IOS7]      = (void *)gl2_delete_vaos;
                d[SLOT_GEN_VAOS_IOS7]         = (void *)gl2_gen_vaos;
                d[SLOT_FENCE_SYNC_IOS7]       = (void *)gl2_fence_sync_apple;
                d[SLOT_DELETE_SYNC_IOS7]      = (void *)gl2_delete_sync_apple;
                d[SLOT_CLIENT_WAIT_SYNC_IOS7] = (void *)gl2_client_wait_sync_apple;
                d[SLOT_WAIT_SYNC_IOS7]        = (void *)gl2_wait_sync_apple;
                d[SLOT_MAP_BUF_RANGE_IOS7]    = (void *)gl2_map_buffer_range;
                d[SLOT_FLUSH_BUF_RANGE_IOS7]  = (void *)gl2_noop_3;
                d[SLOT_PUSH_MARKER_IOS7]      = (void *)gl2_noop_3;
                d[SLOT_POP_MARKER_IOS7]       = (void *)gl2_noop_1;
                d[SLOT_DISCARD_FB_IOS7]       = (void *)gl2_discard_fb_ext;
                d[SLOT_FB_PARAM_APPLE_IOS7]   = (void *)gl2_fb_param_apple;
                d[SLOT_RESOLVE_MSFB_IOS7]     = (void *)gl2_noop_1;
                /* Neutralize NULL / MBXGLEngine_hw _DispatchCrash stubs (mov r3,#0; str r3,[r3]) */
                for (int si = 0; si < 755; si++) {
                    uintptr_t fn = (uintptr_t)d[si];
                    if (!fn) {
                        d[si] = (void *)gl2_noop_ret0;
                    } else if ((fn & 3u) == 0u) {
                        const uint32_t *ins = (const uint32_t *)fn;
                        if (ins[0] == 0xe3a03000u && ins[1] == 0xe5833000u)
                            d[si] = (void *)gl2_noop_ret0;
                    }
                }
            } else {
                /* Wipe stale iOS 4.2.1 MBXGLEngine_hw GLES1 extension slots (755..920,
                 * including _glDrawTexfvOES_Exec at 824/834 which collided with iOS 6
                 * glProgramUniform*EXT in VectorKit / Maps!) before installing iOS 6 slots. */
                { void *volatile *vd = (void *volatile *)d; for (int si = 755; si <= 920; si++) vd[si] = (void *)gl2_noop_ret0; }
                d[SLOT_BIND_VAO_IOS6]         = (void *)gl2_bind_vao;
                d[SLOT_DELETE_VAOS_IOS6]      = (void *)gl2_delete_vaos;
                d[SLOT_GEN_VAOS_IOS6]         = (void *)gl2_gen_vaos;
                d[SLOT_MAP_BUF_RANGE_IOS6]    = (void *)gl2_map_buffer_range;
                d[SLOT_FLUSH_BUF_RANGE_IOS6]  = (void *)gl2_noop_3;
                d[SLOT_PUSH_MARKER_IOS6]      = (void *)gl2_noop_3;
                d[SLOT_POP_MARKER_IOS6]       = (void *)gl2_noop_1;
                d[SLOT_PROG_UNIF_1I_IOS6]     = (void *)gl2_prog_u1i;
                d[SLOT_PROG_UNIF_1F_IOS6]     = (void *)gl2_prog_u1f;
                d[SLOT_PROG_UNIF_2F_IOS6]     = (void *)gl2_prog_u2f;
                d[SLOT_PROG_UNIF_1IV_IOS6]    = (void *)gl2_prog_u1iv;
                d[SLOT_PROG_UNIF_1FV_IOS6]    = (void *)gl2_prog_u1fv;
                d[SLOT_PROG_UNIF_2FV_IOS6]    = (void *)gl2_prog_u2fv;
                d[SLOT_PROG_UNIF_3FV_IOS6]    = (void *)gl2_prog_u3fv;
                d[SLOT_PROG_UNIF_4FV_IOS6]    = (void *)gl2_prog_u4fv;
                d[SLOT_PROG_UNIF_MAT3_IOS6]   = (void *)gl2_prog_umat3;
                d[SLOT_PROG_UNIF_MAT4_IOS6]   = (void *)gl2_prog_umat4;
                d[SLOT_DISCARD_FB_EXT]        = (void *)gl2_discard_fb_ext;
                d[SLOT_FB_PARAM_APPLE_IOS6]   = (void *)gl2_fb_param_apple;
                d[SLOT_RESOLVE_MSFB_IOS6]     = (void *)gl2_noop_1;
                d[SLOT_FENCE_SYNC_APPLE]      = (void *)gl2_fence_sync_apple;
                d[SLOT_DELETE_SYNC_APPLE]     = (void *)gl2_delete_sync_apple;
                d[SLOT_CLIENT_WAIT_SYNC]      = (void *)gl2_client_wait_sync_apple;
                d[SLOT_WAIT_SYNC_APPLE]       = (void *)gl2_wait_sync_apple;
                /* Neutralize NULL / MBXGLEngine_hw _DispatchCrash stubs on iOS 6 */
                for (int si = 0; si < 755; si++) {
                    uintptr_t fn = (uintptr_t)d[si];
                    if (!fn) {
                        d[si] = (void *)gl2_noop_ret0;
                    } else if ((fn & 3u) == 0u) {
                        const uint32_t *ins = (const uint32_t *)fn;
                        if (ins[0] == 0xe3a03000u && ins[1] == 0xe5833000u)
                            d[si] = (void *)gl2_noop_ret0;
                    }
                }
            }
        }
    }
    gli_track_ctx(*ctx_out, shared_ctx, sg);
    char buf[128];
    snprintf(buf, sizeof(buf), "N31GLES2(GLI): created ctx=%p sg=%p flags=0x%x api=%u\n", *ctx_out, sg, flags, api);
    gli_klog(buf);
    return 0; /* kCGLNoError */
}

__attribute__((visibility("default")))
int gliCreateContext(void **ctx_out, void *pf, void **disp, void **disp2, uint32_t flags) {
    return gliCreateContextWithShared(ctx_out, pf, NULL, disp, disp2, flags);
}

__attribute__((visibility("default")))
int gliDestroyContext(void *ctx) {
    if (!ctx) return 0;
    wrap_destroy_context(ctx);
    gli_untrack_ctx(ctx);
    return 0;
}

__attribute__((visibility("default")))
int gliAttachDrawable(void *ctx, uint32_t type, void *drawable) {
    (void)ctx; (void)type; (void)drawable;
    return 0;
}

__attribute__((visibility("default")))
int gliAttachDrawableWithOptions(void *ctx, uint32_t type, void *drawable,
                                 uint32_t opts, const int32_t *params) {
    (void)ctx; (void)type; (void)drawable; (void)opts; (void)params;
    return 0;
}

__attribute__((visibility("default")))
int gliSetInteger(void *ctx, uint32_t pname, const int32_t *params) {
    if (pname == 0x38e && params) {
        /* texImageIOSurface: params[0]=surfaceID, params[1]=target */
        uint32_t sid    = (uint32_t)params[0];
        uint32_t target = (uint32_t)params[1];
        if (!gFnIOSurfaceLookup) {
            void *rtld_default = (void *)(intptr_t)-2;
            gFnIOSurfaceLookup = (fn_iosurf_lookup_t)dlsym(rtld_default, "IOSurfaceLookup");
            gFnCFRelease       = (fn_cf_release_t)dlsym(rtld_default, "CFRelease");
        }
        if (!gFnIOSurfaceLookup) return 10008;
        void *surf = gFnIOSurfaceLookup(sid);
        if (!surf) {
            return 10008;
        }
        int ok = wrap_attach_img(ctx, target, surf);
        if (gFnCFRelease) gFnCFRelease(surf);
        return ok ? 0 : 10008;
    }
    return 0;
}

__attribute__((visibility("default")))
int gliGetInteger(void *ctx, uint32_t pname, int32_t *params) {
    (void)ctx; (void)pname;
    if (params) *params = 0;
    return 0;
}

__attribute__((visibility("default")))
int gliGetAttribute(void *ctx, uint32_t pname, int32_t *params) {
    (void)ctx; (void)pname;
    if (params) *params = 0;
    return 0;
}

__attribute__((visibility("default")))
int gliSetAttribute(void *ctx, uint32_t pname, const int32_t *params) {
    (void)ctx; (void)pname; (void)params;
    return 0;
}

__attribute__((visibility("default")))
int gliCopyAttributes(void *src, void *dst, uint32_t mask) {
    (void)src; (void)dst; (void)mask;
    return 0;
}

__attribute__((visibility("default")))
int gliGetMemoryAnnotationList(void *ctx, void *out) {
    (void)ctx; (void)out;
    return 0;
}

__attribute__((visibility("default")))
int gliBindViewES(void *ctx, void *drawable, uint32_t retained, uint32_t format) {
    static int bv_logs = 0;
    if (bv_logs++ < 8) {
        char buf[112];
        snprintf(buf, sizeof(buf), "N31GLES2(GLI): bindViewES ctx=%p drw=%p ret=%u fmt=0x%x\n", ctx, drawable, retained, format);
        gli_klog(buf);
    }
    if (!gHwBindView) return drawable ? 0 : 1;
    return gHwBindView(ctx, drawable, retained, format);
}

__attribute__((visibility("default")))
int gliPresentViewES(void *ctx) {
    N31GL2Ctx *st = find_ctx(ctx);
    if (st) {
        st->drew_since_flush = 0;
        st->cleared_since_flush = 0;
        st->translucent_drawn = 0;
        st->fb_drawn_mask = 0;
        st->fb_present_mask = 0;
        st->fb_present_high = 0;
    }
    if (!gHwPresentView) return 1;
    return gHwPresentView(ctx);
}
