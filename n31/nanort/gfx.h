#ifndef NANORT_GFX_H
#define NANORT_GFX_H
#include <stdint.h>
const uint8_t *nr_glyph(int c);
void nr_fill_rect(int x, int y, int w, int h, uint32_t rgb);
void nr_text(int x, int y, const char *s, int scale, uint32_t fg);
char *nr_utoa(uint32_t v, char *buf);
#endif
