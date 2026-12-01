/*
 * Host harness for shim.c's boot slot copy (shim_boot_slot), run by
 * tests/boot_slot_test.py on a bundle made by pack_linux.py.
 *
 *   boot_slot_host BUNDLE OUT.dtb
 *
 * Finds the device tree region (0x09f00000) and the file table region
 * (0x0bd00000) through the XBOT header, as the stub does, runs
 * shim_boot_slot() on a copy of the device tree, writes it to OUT.dtb and
 * prints the result (1 copied, 0 nothing to copy, -1 no slot in the tree).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHIM_HOST
static uint32_t fake_reg;
volatile uint32_t *shim_host_reg(uint32_t a) { (void)a; return &fake_reg; }
void shim_host_fail(uint32_t rgb, const char *why)
{
    fprintf(stderr, "shim refused (%06x): %s\n", (unsigned)rgb, why);
    exit(3);
}
#include "../shim.c"

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s BUNDLE OUT.dtb\n", argv[0]);
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    static uint8_t b[16u << 20];
    size_t n = fread(b, 1, sizeof b, f);
    fclose(f);
    uint32_t *h = (uint32_t *)(b + 0x400);
    if (n < 0x1000 || h[0] != 0x544f4258u) { fprintf(stderr, "not an XBOT bundle\n"); return 2; }
    uint8_t *dtb = NULL, *table = NULL;
    uint32_t dtb_len = 0;
    for (uint32_t i = 0; i < h[4]; i++) {
        uint32_t *r = h + 5 + 4 * i;    /* dst_pa, src_off, copy_len, zero_len */
        if (r[1] + r[2] > n) { fprintf(stderr, "region outside the file\n"); return 2; }
        if (r[0] == DTB_PA_C) { dtb = b + r[1]; dtb_len = r[2]; }
        if (r[0] == NRFS_PA) table = b + r[1];
    }
    if (!dtb || !table) { fprintf(stderr, "no device tree or file table region\n"); return 2; }
    const uint32_t *t = (const uint32_t *)table;
    if (t[7] != 32u + 64u * t[1] + BOOT_SLOT) { fprintf(stderr, "no boot slot in the table\n"); return 2; }
    static uint8_t copy[1u << 20];
    memcpy(copy, dtb, dtb_len);
    int r = shim_boot_slot((const volatile char *)(table + 32 + 64 * t[1]), copy, dtb_len);
    FILE *o = fopen(argv[2], "wb");
    if (!o) { perror(argv[2]); return 2; }
    fwrite(copy, 1, dtb_len, o);
    fclose(o);
    printf("%d\n", r);
    return 0;
}
