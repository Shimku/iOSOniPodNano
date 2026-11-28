/* NanoApps SDK raw-surface API on top of nanort, plus the frame loop that
 * the NanoApps resident would normally run: touch -> hb_raw_frame -> present. */
#include "../nanort.h"
#include "../gfx.h"
#include "hb_sdk.h"
#include "hb_heap.h"
#include "hb_raw_surface.h"

void *nanort_hb_aux_block;

/* ---- frame buffer ---- */
uint32_t *hb_raw_fb(void) { return nr_fb(); }
int hb_raw_w(void) { return NR_LCD_W; }
int hb_raw_h(void) { return NR_LCD_H; }
void hb_raw_fill(uint32_t rgb) { nr_fill_rect(0, 0, NR_LCD_W, NR_LCD_H, rgb | 0xff000000u); }
void hb_raw_fill_rect(int x, int y, int w, int h, uint32_t rgb) { nr_fill_rect(x, y, w, h, rgb | 0xff000000u); }
void hb_raw_rect_outline(int x, int y, int w, int h, int t, uint32_t rgb)
{
    hb_raw_fill_rect(x, y, w, t, rgb); hb_raw_fill_rect(x, y + h - t, w, t, rgb);
    hb_raw_fill_rect(x, y, t, h, rgb); hb_raw_fill_rect(x + w - t, y, t, h, rgb);
}
void hb_raw_disc(int cx, int cy, int r, uint32_t rgb)
{
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r) hb_raw_fill_rect(cx + dx, cy + dy, 1, 1, rgb);
}
void hb_raw_blit(int x, int y, int w, int h, const uint32_t *src)
{
    uint32_t *fb = nr_fb();
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < 0 || py >= NR_LCD_H) continue;
        for (int i = 0; i < w; i++) {
            int px = x + i;
            if (px >= 0 && px < NR_LCD_W) fb[py * NR_LCD_W + px] = src[j * w + i] | 0xff000000u;
        }
    }
}

/* ---- input ---- */
static hb_spoint_t s_touch;
void hb_surface_touch_read(hb_spoint_t *out)
{
    nr_touch_t t;
    while (nr_touch_poll(&t)) { s_touch.x = (int16_t)t.x; s_touch.y = (int16_t)t.y; s_touch.down = t.down; }
    *out = s_touch;
}
/* Buttons map one to one. Home and Power are also used by nanort itself
 * (hold Home: back to the iPod; Power: screen off), as in NanoApps. */
bool hb_button_pressed(hb_button_t btn)
{
    static const uint32_t map[5] = { NR_BTN_VOLUP, NR_BTN_VOLDOWN, NR_BTN_HOME, NR_BTN_POWER, NR_BTN_PLAY };
    if ((unsigned)btn >= 5u) return false;
    return (nr_buttons() & map[btn]) != 0;
}

/* ---- misc ---- */
const uint8_t *hb_font8x8_glyph(int c) { return nr_glyph(c); }
uint32_t hb_time_uptime_us(void) { return (uint32_t)nr_time_us(); }
uint32_t hb_time_uptime_ms(void) { return (uint32_t)(nr_time_us() / 1000u); }
void hb_trace_init(void) { }
void hb_trace_log(const char *tag, uint32_t v1, uint32_t v2) { nr_printf("[app] %s %u %u\n", tag, v1, v2); }

/* ---- heap ---- */
uint32_t hb_os_heap_free(void) { return nr_heap_free(); }
uint32_t hb_os_heap_largest(void) { return nr_heap_largest(); }
void *hb_os_alloc(uint32_t size) { return nr_alloc(size); }
void hb_os_free(void *p) { nr_free(p); }

/* ---- files (read-only, packed into the bundle) ---- */
const void *hb_fs_map(const char *path, uint32_t *size) { return nr_file(path, size); }
bool hb_fs_exists(const char *path) { return nr_file(path, 0) != 0; }
uint32_t hb_fs_size(const char *path) { uint32_t n = 0; return nr_file(path, &n) ? n : 0; }
uint32_t hb_fs_read(const char *path, void *buf, uint32_t max)
{
    uint32_t n = 0;
    const void *p = nr_file(path, &n);
    if (!p) return 0;
    if (n > max) n = max;
    memcpy(buf, p, n);
    return n;
}
uint32_t hb_fs_read_chunked(const char *path, void *buf, uint32_t max) { return hb_fs_read(path, buf, max); }

/* ---- the frame loop ---- */
void app_main(void)
{
    hb_raw_init(NR_LCD_W, NR_LCD_H);
    nr_present();
    uint32_t frames = 0;
    uint64_t t0 = nr_time_us();
    for (;;) {
        if (nr_system_poll()) continue;          /* screen off */
        hb_spoint_t t;
        hb_surface_touch_read(&t);
        hb_raw_frame(&t);
        nr_present();
        frames++;
        if (nr_time_us() - t0 >= 10000000u) {
            nr_printf("[nanort] %u fps, heap free %u KiB\n", frames / 10u, nr_heap_free() / 1024u);
            frames = 0; t0 = nr_time_us();
        }
    }
}
