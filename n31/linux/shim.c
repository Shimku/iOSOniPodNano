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
 * Then the Home tiles' boot slot: the iOS app may have written
 * "N7BOOT:<os> [image]" into the slot after the table (pack_linux.py); it is
 * copied into the device tree's /chosen/nano7,boot slot (nano7.dts), the
 * only bytes of the device tree that change, where Linux's PID 1 reads it.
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
#define DTB_PA_C   0x09f00000u          /* pack_linux.py DTB_PA */
#define FB_PA      0x0be00000u
#define BOOT_SLOT  96u                  /* pack_linux.py BOOT_SLOT */
#define FDT_MAGIC  0xd00dfeedu
#define FDT_PROP   3u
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

static const char boot_tag[] = "N7BOOT:";

static uint32_t be32(const volatile uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int has_tag(const volatile char *p)
{
    for (int i = 0; boot_tag[i]; i++)
        if (p[i] != boot_tag[i]) return 0;
    return 1;
}

/*
 * Copy the table's boot slot into the device tree's: the property of exactly
 * BOOT_SLOT bytes whose value starts with the tag, found by walking the
 * structure block (header and sizes checked first). Returns 1 if copied, 0
 * if there was nothing to copy (no slot, empty slot: the Linux home), -1 if
 * the device tree has no slot to take it.
 */
static int shim_boot_slot(const volatile char *slot, volatile uint8_t *dtb, uint32_t dtb_max)
{
    if (!has_tag(slot) || !slot[sizeof boot_tag - 1])
        return 0;
    if (be32(dtb) != FDT_MAGIC)
        return -1;
    uint32_t total = be32(dtb + 4), so = be32(dtb + 8), ss = be32(dtb + 36);
    if (total > dtb_max || so > total || ss > total - so || (so & 3u))
        return -1;
    for (uint32_t o = so; o + 12u + BOOT_SLOT <= so + ss; o += 4u) {
        if (be32(dtb + o) != FDT_PROP || be32(dtb + o + 4) != BOOT_SLOT ||
            !has_tag((const volatile char *)(dtb + o + 12)))
            continue;
        for (uint32_t i = 0; i < BOOT_SLOT - 1u; i++)
            dtb[o + 12 + i] = (uint8_t)slot[i];
        dtb[o + 12 + BOOT_SLOT - 1u] = 0;
        return 1;
    }
    return -1;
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
    /* the table is 32 + 64 * entries bytes, plus the boot slot in bundles
     * made since the Home tiles (older ones have none) */
    if (t[0] != 0x5346524eu || t[1] < 1u ||
        (t[7] != 32u + 64u * t[1] && t[7] != 32u + 64u * t[1] + BOOT_SLOT))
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
    if (dsz == 32u + 64u * t[1] + BOOT_SLOT) {
        const volatile char *slot = (const volatile char *)(t + 8 + 16 * t[1]);
        int r = shim_boot_slot(slot, (volatile uint8_t *)(uintptr_t)DTB_PA_C, 0x00100000u);
        if (r > 0) {
            puts_("[linux-shim] boot target: ");
            for (uint32_t i = sizeof boot_tag - 1; i < BOOT_SLOT && slot[i]; i++)
                putc_(slot[i] >= 32 && slot[i] < 127 ? slot[i] : '?');
            puts_("\n");
        } else if (r < 0) {
            puts_("[linux-shim] boot target given, but the device tree has no slot: Linux home\n");
        }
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
