/*
 * Checks before Linux starts, like nanort's: the file table the stub copied
 * to 0x0bd00000 must be there, the bundle must have been loaded in one piece
 * (".nanort-split" entry zero; Linux cannot join two pieces), and the CRC-32
 * of the bundle (everything except the table) must match. On a problem the
 * screen turns one colour and the iPod restarts by itself after 10 seconds:
 *   red    no file table (not a bundle made by pack_linux.py)
 *   orange loaded in two pieces
 *   yellow CRC-32 does not match (damaged, or not loaded at the address
 *          given to pack_linux.py --base)
 * Runs with the MMU and data cache off, before Linux.
 */
#include <stdint.h>

#ifndef SHIM_HOST
#define REG32(a)   (*(volatile uint32_t *)(uintptr_t)(a))
#else   /* tests/host_linux.c: registers are simulated, a refusal returns */
volatile uint32_t *shim_host_reg(uint32_t a);
void shim_host_fail(uint32_t rgb, const char *why) __attribute__((noreturn));
#define REG32(a)   (*shim_host_reg(a))
#endif
#define UART3      0x3dd00000u
#define TIMER      0x3c700000u
#define WDT        0x3c800000u
#define LCD        0x38900000u
#define DSI_BRIDGE 0x38300000u
#define DSI_HOST   0x3d800000u
#define NRFS_PA    0x0bd00000u
#define FB_PA      0x0be00000u
#define W 240
#define H 432

static uint32_t now_us(void) { return REG32(TIMER + 0x84); }

static void putc_(char c)
{
    uint32_t t0 = now_us();
    while ((REG32(UART3 + 0x18) & (1u << 9)) && now_us() - t0 < 2000u) { }
    REG32(UART3 + 0x20) = (uint8_t)c;
}

static void puts_(const char *s)
{
    for (; *s; s++) { if (*s == '\n') putc_('\r'); putc_(*s); }
}

static void puthex(uint32_t v)
{
    for (int i = 28; i >= 0; i -= 4) putc_("0123456789abcdef"[(v >> i) & 15]);
}

static void dsi_wait(uint32_t mask)
{
    uint32_t t0 = now_us();
    while ((REG32(DSI_HOST + 0x44) & mask) != mask && now_us() - t0 < 20000u) { }
}

/* Fill the screen with one colour and send it to the panel once. */
static void show(uint32_t rgb)
{
    volatile uint32_t *fb = (volatile uint32_t *)FB_PA;
    for (int i = 0; i < W * H; i++) fb[i] = 0xff000000u | rgb;
    /* same order as iOS's n31_lcd_present_fmt(): bridge idle first */
    uint32_t t1 = now_us();
    while ((REG32(DSI_BRIDGE + 0x8c) & 3u) && now_us() - t1 < 30000u) { }
    if (REG32(DSI_BRIDGE + 0x8c) & 3u) REG32(DSI_BRIDGE + 0x80) = 0;
    REG32(LCD + 0x20) = 0x002107ffu;
    REG32(LCD + 0x24) = FB_PA;
    REG32(LCD + 0x28) = W;
    REG32(LCD + 0x2c) = 0;
    REG32(LCD + 0x30) = (W << 16) | H;
    REG32(LCD + 0x34) = 0;
    REG32(LCD + 0x04) = (REG32(LCD + 0x04) & ~0x20u) | 0x10u;
    REG32(DSI_BRIDGE + 0x80) = 1;
    REG32(DSI_HOST + 0x10) &= ~(1u << 28);
    REG32(DSI_HOST + 0x38) = 0x0000002au;
    REG32(DSI_HOST + 0x38) = 0x000000efu;
    REG32(DSI_HOST + 0x34) = 0x00000529u;
    dsi_wait(0x500000u);
    REG32(DSI_HOST + 0x10) &= ~(1u << 28);
    REG32(DSI_HOST + 0x38) = 0x0100002bu;
    REG32(DSI_HOST + 0x38) = 0x000000afu;
    REG32(DSI_HOST + 0x34) = 0x00000529u;
    dsi_wait(0x500000u);
    REG32(DSI_HOST + 0x34) = 0x00002c05u;
    dsi_wait(0x400000u);
    uint32_t t0 = now_us();
    while (now_us() - t0 < 20000u) { }
    REG32(DSI_BRIDGE + 0x80) = 0;
}

static void fail(uint32_t rgb, const char *why)
{
#ifdef SHIM_HOST
    shim_host_fail(rgb, why);
#endif
    puts_("[linux-shim] not started: ");
    puts_(why);
    puts_("\n[linux-shim] the iPod restarts in 10 seconds\n");
    show(rgb);
    uint32_t t0 = now_us();
    while (now_us() - t0 < 10000000u) { }
    REG32(WDT) = 0x00100000u;           /* same write as iOS's reboot */
    for (;;) __asm__ volatile("wfi");
}

static uint32_t crc_table[256];

static uint32_t crc32_update(uint32_t c, const uint8_t *p, uint32_t n)
{
    c = ~c;
    while (n--) c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}

void shim_check(void)
{
#ifdef SHIM_TEST_DIRTY
    uint32_t t1;
#endif
    const volatile uint32_t *t = (const volatile uint32_t *)NRFS_PA;
    puts_("[linux-shim] checking the bundle\n");
    /* header: magic, count, bundle_start, bundle_end, bootargs, crc, dir_off, dir_size */
    if (t[0] != 0x5346524eu || t[1] < 1u || t[7] != 32u + 64u * t[1])
        fail(0xff0000u, "no file table");
    uint32_t bs = t[2], be = t[3], crc = t[5], doff = t[6], dsz = t[7];
    const volatile uint32_t *last = t + 8 + 16 * (t[1] - 1);
    const char *want = ".nanort-split";
    for (int i = 0; want[i]; i++)
        if (((const volatile char *)last)[i] != want[i]) fail(0xff0000u, "no file table");
    if (last[14] || last[15])
        fail(0xff8000u, "loaded in two pieces (not supported for Linux)");
    if (bs & 0xfffu || be <= bs || be > 0x0bd00000u || bs < 0x08000000u || doff + dsz > be - bs)
        fail(0xff0000u, "bad bundle place");
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
    uint32_t c = crc32_update(0, (const uint8_t *)(uintptr_t)bs, doff);
    c = crc32_update(c, (const uint8_t *)(uintptr_t)(bs + doff + dsz), be - bs - doff - dsz);
    if (c != crc) {
        puts_("[linux-shim] CRC ");
        puthex(c);
        puts_(" expected ");
        puthex(crc);
        puts_("\n");
        fail(0xffff00u, "CRC-32 does not match (damaged, or loaded at another address)");
    }
    puts_("[linux-shim] bundle OK, starting Linux\n");
#ifdef SHIM_TEST_DIRTY
    /* Test build only (make dirty): leave the hardware the way the iPod
     * software might: timer channels running with interrupts on and
     * pending, interrupt lines enabled, the priority mask closed, the edge
     * glue changed, and the DSI bridge left on in the middle of a frame. */
    static const uint16_t ch[] = { 0x00, 0x40, 0x60, 0xa0, 0xc0 };
    for (unsigned i = 0; i < sizeof ch / sizeof ch[0]; i++) {
        REG32(TIMER + ch[i] + 0x08) = 3000u;
        REG32(TIMER + ch[i] + 0x00) = 0x7000u | (1u << 6);
        REG32(TIMER + ch[i] + 0x04) = 3u;
    }
    REG32(0x38e00010u) = 0xffffffffu;   /* VIC0 enable all */
    REG32(0x38e01010u) = 0xffffffffu;   /* VIC1 enable all */
    REG32(0x38e00024u) = 0u;            /* priority mask closed */
    REG32(0x38e01024u) = 0u;
    REG32(0x38e02008u) = 0u;
    REG32(DSI_BRIDGE + 0x80) = 1;
    t1 = now_us();
    while (now_us() - t1 < 50000u) { }  /* let interrupts become pending */
    puts_("[linux-shim] test build: hardware left dirty\n");
#endif
}
