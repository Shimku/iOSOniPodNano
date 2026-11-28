/* nanort system behaviour shared by every app: the way back to the iPod's
 * own software, the sleep button, and the error screen. Every wait here
 * has a time limit, so a button or PMU fault cannot hang the app. */
#include "nanort.h"
#include "gfx.h"

#define REG32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define WDT 0x3c800000u
#define HOME_HOLD_US 2000000u
#define FAIL_RESTART_S 60u

/* Wrap s into lines of at most cols characters at scale 1 (8 px glyphs),
 * starting at y; returns the next free y. */
static int text_wrap(int x, int y, const char *s, int cols, uint32_t rgb)
{
    char line[40];
    while (*s) {
        int n = 0, cut = -1;
        while (s[n] && s[n] != '\n' && n < cols) { if (s[n] == ' ') cut = n; n++; }
        if (s[n] && s[n] != '\n' && n == cols && cut > 0) n = cut;
        for (int i = 0; i < n && i < (int)sizeof(line) - 1; i++) line[i] = s[i];
        line[n < (int)sizeof(line) - 1 ? n : (int)sizeof(line) - 1] = 0;
        nr_text(x, y, line, 1, rgb);
        y += 13;
        s += n;
        while (*s == ' ' || *s == '\n') s++;
    }
    return y;
}

static void message_screen(uint32_t band, const char *title, const char *l1, const char *l2,
                           const char *l3, const char *foot)
{
    nr_fill_rect(0, 0, NR_LCD_W, NR_LCD_H, 0x0d1117);
    nr_fill_rect(0, 0, NR_LCD_W, 64, band);
    nr_text(12, 24, title, 2, 0xffffff);
    int y = 84;
    if (l1) y = text_wrap(12, y, l1, 27, 0xf0f6fc) + 10;
    if (l2) y = text_wrap(12, y, l2, 27, 0xc9d1d9) + 10;
    if (l3) y = text_wrap(12, y, l3, 27, 0x8b949e) + 10;
    if (foot) text_wrap(12, 360, foot, 27, 0x7cfc9a);
}

void nr_restart_to_ipod(void)
{
    message_screen(0x1f6feb, "Restarting", "Going back to the iPod.", 0, 0, 0);
    nr_present();
    nr_present_wait();
    nr_puts("[nanort] restarting to the iPod (watchdog)\n");
    nr_delay_us(300000);
    __asm__ volatile("cpsid aif" ::: "memory");
    REG32(WDT) = 0x00100000u;           /* same write as iOS's n31_wdt_reboot */
    __asm__ volatile("dsb sy" ::: "memory");
    for (;;) __asm__ volatile("wfi");
}

static int s_in_fail;

void nr_fail(const char *title, const char *l1, const char *l2, const char *l3)
{
    if (s_in_fail++) {                  /* failed while showing a failure */
        __asm__ volatile("cpsid aif" ::: "memory");
        REG32(WDT) = 0x00100000u;
        for (;;) __asm__ volatile("wfi");
    }
    nr_printf("[nanort] FAIL %s | %s | %s | %s\n", title, l1 ? l1 : "", l2 ? l2 : "", l3 ? l3 : "");
    uint64_t t0 = nr_time_us(), home_t = 0;
    uint32_t shown = 0xffffffffu;
    for (;;) {
        uint32_t left = FAIL_RESTART_S - (uint32_t)((nr_time_us() - t0) / 1000000u);
        if ((int32_t)left <= 0) nr_restart_to_ipod();
        if (left != shown) {
            char n[12];
            const char *a = "Hold Home for 2 seconds to go back to the iPod. Restarting by itself in ";
            message_screen(0xb62324, title, l1, l2, l3, 0);
            text_wrap(12, 352, a, 27, 0x7cfc9a);
            nr_utoa(left, n);
            nr_text(12, 404, n, 2, 0x7cfc9a);
            nr_text(12 + 16 * (int)strlen(n) + 8, 408, "seconds", 1, 0x7cfc9a);
            nr_present();
            shown = left;
        }
        uint32_t b = nr_buttons();
        if (b & NR_BTN_HOME) {
            if (!home_t) home_t = nr_time_us();
            else if (nr_time_us() - home_t >= HOME_HOLD_US) nr_restart_to_ipod();
        } else home_t = 0;
        nr_delay_us(10000);
    }
}

/* ---- per-frame system keys ---- */
static uint64_t s_home_t;
static uint32_t s_prev;
static int s_screen_off;
static int s_bl_saved;

static uint32_t *s_saved_frame;
static uint8_t s_reg26;

/* Same as iOS's display-off (n31_display_set_power): the frame goes black,
 * then the backlight is switched off with PMU reg 0x26 bit 0. On wake the
 * backlight bit is restored and the app's frame is put back. */
static void screen_off(void)
{
    uint32_t n = NR_LCD_W * NR_LCD_H * 4;
    if (!s_saved_frame) s_saved_frame = nr_alloc(n);
    if (s_saved_frame) memcpy(s_saved_frame, nr_fb(), n);
    nr_fill_rect(0, 0, NR_LCD_W, NR_LCD_H, 0);
    nr_present();
    nr_present_wait();
    s_bl_saved = nr_pmu_read(0x26, &s_reg26, 1);
    if (s_bl_saved && (s_reg26 & 1u)) (void)nr_pmu_write(0x26, (uint8_t)(s_reg26 & ~1u));
    s_screen_off = 1;
    nr_puts("[nanort] screen off\n");
}

static void screen_on(void)
{
    if (s_bl_saved && (s_reg26 & 1u)) (void)nr_pmu_write(0x26, s_reg26);
    if (s_saved_frame) memcpy(nr_fb(), s_saved_frame, NR_LCD_W * NR_LCD_H * 4);
    nr_present();
    s_screen_off = 0;
    nr_puts("[nanort] screen on\n");
}

int nr_system_poll(void)
{
    uint32_t b = nr_buttons();
    uint32_t pressed = b & ~s_prev;
    s_prev = b;
    if (s_screen_off) {
        if (pressed) {
            screen_on();
            s_home_t = 0;
            return 0;
        }
        nr_delay_us(20000);
        return 1;
    }
    if (b & NR_BTN_HOME) {
        if (!s_home_t) s_home_t = nr_time_us();
        else if (nr_time_us() - s_home_t >= HOME_HOLD_US) nr_restart_to_ipod();
    } else s_home_t = 0;
    if (pressed & NR_BTN_POWER) { screen_off(); return 1; }
    return 0;
}
