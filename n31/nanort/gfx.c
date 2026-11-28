/* nanort drawing helpers: fills and 8x8 text into the frame buffer. */
#include "nanort.h"
#include "gfx.h"
#include "third_party/font8x8_basic.h"   /* public domain, Daniel Hepper */

const uint8_t *nr_glyph(int c)
{
    /* font8x8_basic has the leftmost pixel in bit 0; callers here and the
     * NanoApps SDK expect it in bit 7, so mirror each row once. */
    static uint8_t mirrored[128][8];
    static int ready;
    if (!ready) {
        for (int g = 0; g < 128; g++)
            for (int r = 0; r < 8; r++) {
                uint8_t v = (uint8_t)font8x8_basic[g][r], m = 0;
                for (int b = 0; b < 8; b++) if (v & (1u << b)) m |= (uint8_t)(0x80u >> b);
                mirrored[g][r] = m;
            }
        ready = 1;
    }
    return mirrored[(unsigned)c & 127u];
}

void nr_fill_rect(int x, int y, int w, int h, uint32_t rgb)
{
    uint32_t *fb = nr_fb();
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > NR_LCD_W) w = NR_LCD_W - x;
    if (y + h > NR_LCD_H) h = NR_LCD_H - y;
    for (int j = 0; j < h; j++) {
        uint32_t *row = fb + (y + j) * NR_LCD_W + x;
        for (int i = 0; i < w; i++) row[i] = rgb;
    }
}

void nr_text(int x, int y, const char *s, int scale, uint32_t fg)
{
    uint32_t *fb = nr_fb();
    for (; *s; s++, x += 8 * scale) {
        const uint8_t *g = nr_glyph(*s);
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++) {
                if (!(g[r] & (0x80u >> c))) continue;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++) {
                        int px = x + c * scale + sx, py = y + r * scale + sy;
                        if (px >= 0 && px < NR_LCD_W && py >= 0 && py < NR_LCD_H)
                            fb[py * NR_LCD_W + px] = fg;
                    }
            }
    }
}

/* small decimal formatter for on-screen numbers */
char *nr_utoa(uint32_t v, char *buf)
{
    char t[11]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (int i = 0; i < n; i++) buf[i] = t[n - 1 - i];
    buf[n] = 0;
    return buf;
}
