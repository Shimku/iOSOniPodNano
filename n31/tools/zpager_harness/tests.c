/* Host tests for the kernel's in-memory page compressor (n31_zpager.c).
 * 1. Every compressed page decompresses back to exactly the original.
 * 2. The decompressor gives the same result as a plain byte-by-byte reference
 *    decoder, also on random (invalid) input, and never writes past the page. */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
typedef int boolean_t;
#define TRUE 1
#define FALSE 0
#include "lz4_extract.inc"

/* Reference: the straightforward LZ4 block decoder (byte-by-byte match copy). */
static int ref_decompress(const uint8_t *src, uint32_t src_len, uint8_t *dst)
{
    uint32_t ip = 0, op = 0;
    while (ip < src_len) {
        uint8_t tok = src[ip++];
        uint32_t lit = tok >> 4;
        if (lit == 15u) { uint8_t b; do { if (ip >= src_len) return -1; b = src[ip++]; lit += b; } while (b == 255u); }
        if (ip + lit > src_len || op + lit > 4096u) return -1;
        memcpy(dst + op, src + ip, lit); ip += lit; op += lit;
        if (ip >= src_len) break;
        if (ip + 2u > src_len) return -1;
        uint32_t off = src[ip] | ((uint32_t)src[ip + 1] << 8); ip += 2;
        if (off == 0u || off > op) return -1;
        uint32_t m = (tok & 15u) + 4u;
        if ((tok & 15u) == 15u) { uint8_t b; do { if (ip >= src_len) return -1; b = src[ip++]; m += b; } while (b == 255u); }
        if (op + m > 4096u) return -1;
        for (uint32_t k = 0; k < m; k++, op++) dst[op] = dst[op - off];
    }
    return op == 4096u ? 4096 : -1;
}

static uint32_t rs = 777;
static uint32_t rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 8; }

int main(void)
{
    static uint8_t src[4096], cmp[2048], a[4096 + 64], b[4096 + 64];
    long cases = 0, bad = 0;
    for (int it = 0; it < 300000; it++) {
        /* pages made of short repeating patterns (period 1..9) with some noise */
        int per = 1 + rnd() % 9;
        uint8_t pat[16];
        for (int i = 0; i < 16; i++) pat[i] = rnd();
        for (int i = 0; i < 4096; i++) src[i] = (rnd() % (1 + it % 50) == 0) ? rnd() : pat[i % per];
        uint32_t len = n31_lz4_compress_4k(src, cmp, 2046);
        if (!len) continue;
        cases++;
        memset(a, 0xaa, sizeof a);
        int r = n31_lz4_decompress_4k(cmp, len, a);
        if (r != 4096 || memcmp(a, src, 4096) || a[4096] != 0xaa) { if (bad < 5) printf("round trip wrong, case %d\n", it); bad++; }
    }
    for (int it = 0; it < 500000; it++) {
        uint8_t g[400];
        int n = rnd() % 400;
        for (int i = 0; i < n; i++) g[i] = (rnd() % 4 == 0) ? rnd() : (rnd() % 16);
        memset(a, 0xaa, sizeof a); memset(b, 0xaa, sizeof b);
        int ra = n31_lz4_decompress_4k(g, n, a), rb = ref_decompress(g, n, b);
        cases++;
        if (ra != rb || memcmp(a, b, sizeof a)) { if (bad < 10) printf("differs from reference, case %d\n", it); bad++; }
    }
    printf("%ld cases, %ld wrong\n%s\n", cases, bad, bad ? "SOME TESTS FAILED" : "all tests passed");
    return bad != 0;
}
