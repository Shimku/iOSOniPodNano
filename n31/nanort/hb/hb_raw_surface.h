#ifndef NANORT_HB_RAW_SURFACE_H
#define NANORT_HB_RAW_SURFACE_H
#include <stdint.h>
#include "hb_surface_input.h"
/* implemented by the app */
void hb_raw_init(int w, int h);
void hb_raw_frame(const hb_spoint_t *touch);
/* runtime */
uint32_t *hb_raw_fb(void);
int       hb_raw_w(void);
int       hb_raw_h(void);
void hb_raw_fill(uint32_t rgb);
void hb_raw_fill_rect(int x, int y, int w, int h, uint32_t rgb);
void hb_raw_rect_outline(int x, int y, int w, int h, int t, uint32_t rgb);
void hb_raw_disc(int cx, int cy, int r, uint32_t rgb);
void hb_raw_blit(int x, int y, int w, int h, const uint32_t *src);
#endif
