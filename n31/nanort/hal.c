/* nanort hardware layer: UART3 console, the 64-bit microsecond timer, the
 * LCD window + MIPI-DSI present sequence (from xnu/pexpert/arm/
 * pe_s5l8740_n31.c, which is what iOS uses on real hardware) and the SPI2
 * touch controller (the kernel's n31_touch_transport.c, compiled as is). */
#include "nanort.h"
#include <stdarg.h>

#define REG32(a) (*(volatile uint32_t *)(uintptr_t)(a))

#define UART3      0x3dd00000u
#define TIMER      0x3c700000u
#define LCD        0x38900000u
#define DSI_BRIDGE 0x38300000u
#define DSI_HOST   0x3d800000u
#define CLKCON     0x3c500000u
#define GPIO       0x3cf00000u
#define EXTINT     0x39700000u

/* ---------- console (UART3 + the NLOG ring the iOS tools read) ---------- */
void nr_putc(char c)
{
    for (int i = 0; i < 4096 && (REG32(UART3 + 0x18) & (1u << 9)); i++) { }
    REG32(UART3 + 0x20) = (uint8_t)c;
    volatile uint32_t *log = (volatile uint32_t *)NR_LOGBUF;
    if (log[0] == 0x474f4c4eu && log[1] < 0x3f000u - 8u) {
        ((volatile char *)(NR_LOGBUF + 8))[log[1]] = c;
        log[1] = log[1] + 1;
    }
}

void nr_puts(const char *s) { while (*s) { if (*s == '\n') nr_putc('\r'); nr_putc(*s++); } }

static void put_u(uint32_t v, unsigned base, int width, char pad)
{
    char b[12]; int n = 0;
    do { b[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
    while (n < width) b[n++] = pad;
    while (n) nr_putc(b[--n]);
}

void nr_printf(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') { if (*fmt == '\n') nr_putc('\r'); nr_putc(*fmt); continue; }
        fmt++;
        char pad = ' '; int width = 0;
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        switch (*fmt) {
        case 'd': { int v = va_arg(ap, int); if (v < 0) { nr_putc('-'); v = -v; } put_u((uint32_t)v, 10, width, pad); break; }
        case 'u': put_u(va_arg(ap, uint32_t), 10, width, pad); break;
        case 'x': put_u(va_arg(ap, uint32_t), 16, width, pad); break;
        case 's': nr_puts(va_arg(ap, const char *)); break;
        case 'c': nr_putc((char)va_arg(ap, int)); break;
        default: nr_putc(*fmt); break;
        }
    }
    va_end(ap);
}

/* ---------- time ---------- */
uint64_t nr_time_us(void)
{
    uint32_t hi1, lo, hi2;
    do {
        hi1 = REG32(TIMER + 0x80);
        lo  = REG32(TIMER + 0x84);
        hi2 = REG32(TIMER + 0x80);
    } while (hi1 != hi2);
    return ((uint64_t)hi1 << 32) | lo;
}

void nr_delay_us(uint32_t us)
{
    uint64_t t0 = nr_time_us();
    while (nr_time_us() - t0 < us) { }
}

/* ---------- caches ---------- */
void nr_dcache_clean_range(const void *p, uint32_t n)
{
    uintptr_t a = (uintptr_t)p & ~31u, end = (uintptr_t)p + n;
    for (; a < end; a += 32)
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a) : "memory"); /* DCCMVAC */
    __asm__ volatile("dsb sy" ::: "memory");
}

/* ---------- display ---------- */
/* Two buffers: the panel reads one while the app draws the other. After a
 * present the shown frame is copied into the new back buffer, so apps that
 * only redraw what changed keep working. */
static uint32_t s_back = NR_FB1;
uint32_t *nr_fb(void) { return (uint32_t *)s_back; }

static uint64_t s_dsi_start;
static int s_dsi_active;

static void dsi_wait(uint32_t mask)
{
    uint64_t t0 = nr_time_us();
    while ((REG32(DSI_HOST + 0x44) & mask) != mask)
        if (nr_time_us() - t0 > 20000u) break;
}

/* Finish the previous frame's scan-out (the panel reads for about 18 ms). */
static void dsi_finish(void)
{
    if (!s_dsi_active) return;
    while (nr_time_us() - s_dsi_start < 18000u) {
        if (nr_time_us() - s_dsi_start >= 15500u && (REG32(DSI_BRIDGE + 0x8c) & 3u) == 0)
            break;
    }
    s_dsi_active = 0;
    __asm__ volatile("dsb sy" ::: "memory");
    REG32(DSI_BRIDGE + 0x80) = 0;
    __asm__ volatile("dsb sy" ::: "memory");
}

void nr_present_wait(void) { dsi_finish(); }

void nr_present(void)
{
    uint32_t show = s_back;
    nr_dcache_clean_range((void *)show, NR_LCD_W * NR_LCD_H * 4);
    dsi_finish();
    uint64_t t0 = nr_time_us();
    while (REG32(DSI_BRIDGE + 0x8c) & 3u) {
        if (nr_time_us() - t0 > 30000u) { REG32(DSI_BRIDGE + 0x80) = 0; break; }
    }
    REG32(LCD + 0x20) = 0x002107ffu;              /* window 0: 32-bit, opaque */
    REG32(LCD + 0x24) = show;
    REG32(LCD + 0x28) = NR_LCD_W;                 /* stride in pixels */
    REG32(LCD + 0x2c) = 0;
    REG32(LCD + 0x30) = (NR_LCD_W << 16) | NR_LCD_H;
    REG32(LCD + 0x34) = 0;
    REG32(LCD + 0x04) = (REG32(LCD + 0x04) & ~0x20u) | 0x10u;
    __asm__ volatile("dsb sy" ::: "memory");

    REG32(DSI_BRIDGE + 0x80) = 1;
    REG32(DSI_HOST + 0x10) &= ~(1u << 28);        /* column 0..239 */
    REG32(DSI_HOST + 0x38) = 0x0000002au;
    REG32(DSI_HOST + 0x38) = 0x000000efu;
    REG32(DSI_HOST + 0x34) = 0x00000529u;
    dsi_wait(0x500000u);
    REG32(DSI_HOST + 0x10) &= ~(1u << 28);        /* page 0..431 */
    REG32(DSI_HOST + 0x38) = 0x0100002bu;
    REG32(DSI_HOST + 0x38) = 0x000000afu;
    REG32(DSI_HOST + 0x34) = 0x00000529u;
    dsi_wait(0x500000u);
    REG32(DSI_HOST + 0x34) = 0x00002c05u;         /* memory write start */
    dsi_wait(0x400000u);
    s_dsi_start = nr_time_us();
    s_dsi_active = 1;
    s_back = (show == NR_FB0) ? NR_FB1 : NR_FB0;
    memcpy((void *)s_back, (const void *)show, NR_LCD_W * NR_LCD_H * 4);
}

/* ---------- touch ---------- */
#include "IOS7LeoTouchTransport.h"

static const uint32_t s_touch_regions[4] = { 0x3d200000u, CLKCON, GPIO, EXTINT };
static uint32_t t_read(void *c, uint32_t r, uint32_t o) { (void)c; return REG32(s_touch_regions[r & 3] + o); }
static void t_write(void *c, uint32_t r, uint32_t o, uint32_t v) { (void)c; REG32(s_touch_regions[r & 3] + o) = v; }
static uint64_t t_now(void *c) { (void)c; return nr_time_us() * 1000u; }
static int t_delay(void *c, uint32_t us) { (void)c; nr_delay_us(us); return 0; }
static LeoTouchState s_touch;

int nr_touch_init(void)
{
    LeoTouchIO io = { 0, t_read, t_write, t_now, t_delay, 0 };
    return leo_touch_transport_init(&s_touch, &io);
}

int nr_touch_poll(nr_touch_t *t)
{
    LeoTouchReport r;
    if (leo_touch_transport_poll(&s_touch, &r) != 1) return 0;
    t->x = r.x; t->y = r.y; t->down = r.down;
    return 1;
}
