/* Counts ARM instructions per page decompression (run under qemu-arm, see bench_arm.sh).
 * Freestanding: no C library. memcpy/memset here are simple word/byte loops. */
#include <stdint.h>
typedef unsigned int size_t;
typedef int boolean_t;
#define TRUE 1
#define FALSE 0
void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *a = d; const uint8_t *b = s;
    if ((((uintptr_t)a | (uintptr_t)b) & 3u) == 0) { while (n >= 4) { *(uint32_t *)a = *(const uint32_t *)b; a += 4; b += 4; n -= 4; } }
    while (n--) *a++ = *b++;
    return d;
}
void *memset(void *d, int c, size_t n)
{
    uint8_t *a = d; uint32_t w = (uint8_t)c * 0x01010101u;
    while (n && ((uintptr_t)a & 3u)) { *a++ = (uint8_t)c; n--; }
    while (n >= 4) { *(uint32_t *)a = w; a += 4; n -= 4; }
    while (n--) *a++ = (uint8_t)c;
    return d;
}
#include "lz4_extract.inc"
static uint8_t src[4096], cmp[2048], out[4096];
static uint32_t rs = 99;
static uint32_t rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 8; }
static void sys_exit(int c)
{
    register int r0 __asm__("r0") = c; register int r7 __asm__("r7") = 1;
    __asm__ volatile("svc 0" :: "r"(r0), "r"(r7));
}
static void fill(int kind)
{
    for (int i = 0; i < 4096; i++) {
        if (kind == 0) src[i] = (uint8_t)(0x11223344u >> (8 * (i & 3)));          /* one 32-bit colour */
        else if (kind == 1) src[i] = (i & 1) ? 0x7b : 0xef;                          /* one 16-bit colour */
        else if (kind == 2) src[i] = 0xff;                                           /* white */
        else if (kind == 3) src[i] = ((i & 31) == 4) ? (uint8_t)(i >> 5) : ((i & 31) < 8 ? 0x11 : 0); /* structs */
        else src[i] = (rnd() % 8 == 0) ? rnd() : 0;                                  /* sparse */
    }
}
void _start(void)
{
    fill(KIND);
    uint32_t len = n31_lz4_compress_4k(src, cmp, 2046);
    int r = 0;
    for (int i = 0; i < REPS; i++) r |= n31_lz4_decompress_4k(cmp, len, out) != 4096;
    for (int i = 0; REPS && i < 4096; i++) if (out[i] != src[i]) r = 1;
    sys_exit(r);
}
