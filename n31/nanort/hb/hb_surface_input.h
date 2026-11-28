#ifndef NANORT_HB_SURFACE_INPUT_H
#define NANORT_HB_SURFACE_INPUT_H
#include <stdint.h>
typedef struct { int16_t x, y; int down; } hb_spoint_t;
void hb_surface_touch_read(hb_spoint_t *out);
#endif
