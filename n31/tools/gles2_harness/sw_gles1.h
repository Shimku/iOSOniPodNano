/* Small software OpenGL ES 1.1 used only by the GLES2 shim test harness.
 * It stands in for MBXGLEngine_hw on a Linux host: the shim's GLES 1.1 calls
 * land here and are drawn into a 240x432 RGBA framebuffer. */
#ifndef SW_GLES1_H
#define SW_GLES1_H
#include <stdint.h>

#define SW_W 240
#define SW_H 432
#define SW_SLOTS 1100

void sw_install(void **disp);                   /* fill a GLI dispatch table */
void *sw_ctx(void);                             /* the context pointer */
void sw_clear_color(float r, float g, float b, float a);
uint32_t sw_gen_id(void);
int sw_write_ppm(const char *path);
#endif
