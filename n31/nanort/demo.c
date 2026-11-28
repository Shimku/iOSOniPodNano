/* nanort test pattern: colour bars, a gradient, a grid, live memory and
 * frame-rate numbers, and a trail wherever the screen is touched. */
#include "nanort.h"
#include "gfx.h"

static uint32_t s_trail[64][2];
static int s_ntrail;

static void pattern(uint32_t frame, uint32_t fps, const nr_touch_t *t)
{
    static const uint32_t bars[8] = { 0xffffff, 0xffff00, 0x00ffff, 0x00ff00, 0xff00ff, 0xff0000, 0x0000ff, 0x000000 };
    uint32_t *fb = nr_fb();
    for (int i = 0; i < 8; i++) nr_fill_rect(i * 30, 0, 30, 120, bars[i]);
    for (int y = 120; y < 200; y++)
        for (int x = 0; x < NR_LCD_W; x++) {
            uint32_t v = (uint32_t)(x * 255 / (NR_LCD_W - 1));
            fb[y * NR_LCD_W + x] = (y < 140) ? v << 16 : (y < 160) ? v << 8 : (y < 180) ? v : v * 0x010101u;
        }
    nr_fill_rect(0, 200, NR_LCD_W, NR_LCD_H - 200, 0x101820);
    for (int x = 0; x < NR_LCD_W; x += 20) nr_fill_rect(x, 200, 1, NR_LCD_H - 200, 0x243040);
    for (int y = 200; y < NR_LCD_H; y += 20) nr_fill_rect(0, y, NR_LCD_W, 1, 0x243040);
    /* a box that moves one pixel per frame, to show the screen updating */
    nr_fill_rect((int)(frame % (NR_LCD_W - 16)), 206, 16, 16, 0xffb000);

    char n[12];
    nr_text(8, 232, "nanort", 3, 0xffffff);
    nr_text(8, 262, "full-memory mode", 1, 0x9fb3c8);
    nr_text(8, 280, "heap free MiB:", 1, 0x9fb3c8);
    nr_text(128, 280, nr_utoa(nr_heap_free() >> 20, n), 1, 0x7cfc9a);
    nr_text(8, 292, "fps:", 1, 0x9fb3c8);
    nr_text(48, 292, nr_utoa(fps, n), 1, 0x7cfc9a);
    nr_text(8, 304, "touch:", 1, 0x9fb3c8);
    if (t->down) {
        nr_text(64, 304, nr_utoa((uint32_t)t->x, n), 1, 0x7cfc9a);
        nr_text(104, 304, nr_utoa((uint32_t)t->y, n), 1, 0x7cfc9a);
    } else {
        nr_text(64, 304, "-", 1, 0x7cfc9a);
    }
    /* buttons, lit while held */
    static const char *bn[5] = { "HOME", "SLEEP", "PLAY", "VOL+", "VOL-" };
    uint32_t b = nr_buttons();
    for (int i = 0; i < 5; i++) {
        int x = 8 + i * 46;
        nr_fill_rect(x, 320, 42, 18, (b & (1u << i)) ? 0x2ea043 : 0x243040);
        nr_text(x + 4, 325, bn[i], 1, 0xffffff);
    }
    nr_text(8, 346, "hold HOME: back to the iPod", 1, 0x9fb3c8);
    for (int i = 0; i < s_ntrail; i++)
        nr_fill_rect((int)s_trail[i][0] - 3, (int)s_trail[i][1] - 3, 7, 7, 0xff4060);
    if (t->down) {
        nr_fill_rect(t->x - 12, t->y, 25, 1, 0xffffff);
        nr_fill_rect(t->x, t->y - 12, 1, 25, 0xffffff);
    }
}

__attribute__((weak)) void app_main(void)
{
    nr_touch_t t = { 0, 0, 0 };
    uint32_t frame = 0, frames = 0, fps = 0;
    uint64_t t_fps = nr_time_us();
    for (;;) {
        if (nr_system_poll()) continue;          /* screen off */
        nr_touch_t r;
        while (nr_touch_poll(&r)) {
            if (r.down && !t.down) nr_printf("[nanort] touch down %d,%d\n", r.x, r.y);
            if (!r.down && t.down) nr_printf("[nanort] touch up %d,%d\n", r.x, r.y);
            t = r;
            if (t.down) {
                if (s_ntrail == 64) { for (int i = 1; i < 64; i++) { s_trail[i - 1][0] = s_trail[i][0]; s_trail[i - 1][1] = s_trail[i][1]; } s_ntrail--; }
                s_trail[s_ntrail][0] = (uint32_t)t.x; s_trail[s_ntrail][1] = (uint32_t)t.y; s_ntrail++;
            }
        }
        static uint32_t pb;
        uint32_t b = nr_buttons();
        if (b != pb) { nr_printf("[nanort] buttons %x\n", b); pb = b; }
        pattern(frame++, fps, &t);
        nr_present();
        frames++;
        uint64_t now = nr_time_us();
        if (now - t_fps >= 1000000u) {
            fps = frames; frames = 0; t_fps = now;
            if (frame < 400) nr_printf("[nanort] frame %u, %u fps\n", frame, fps);
        }
    }
}
