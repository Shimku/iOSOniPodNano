/* Integer helpers that clang calls on armv6 (no hardware divide). iPhone OS 3
 * keeps these in libgcc_s rather than libSystem, so the app carries its own. */
#include <stdint.h>

unsigned int __udivsi3(unsigned int n, unsigned int d)
{
    unsigned int q = 0, r = 0;
    if (!d) return 0xffffffffu;
    for (int i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= 1u << i; }
    }
    return q;
}
unsigned int __umodsi3(unsigned int n, unsigned int d) { return n - __udivsi3(n, d) * d; }
int __divsi3(int a, int b)
{
    unsigned int ua = a < 0 ? 0u - (unsigned int)a : (unsigned int)a;
    unsigned int ub = b < 0 ? 0u - (unsigned int)b : (unsigned int)b;
    unsigned int q = __udivsi3(ua, ub);
    return ((a < 0) != (b < 0)) ? -(int)q : (int)q;
}
int __modsi3(int a, int b) { return a - __divsi3(a, b) * b; }
uint64_t __udivdi3(uint64_t n, uint64_t d)
{
    uint64_t q = 0, r = 0;
    if (!d) return ~(uint64_t)0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1u);
        if (r >= d) { r -= d; q |= (uint64_t)1 << i; }
    }
    return q;
}
uint64_t __umoddi3(uint64_t n, uint64_t d) { return n - __udivdi3(n, d) * d; }
uint64_t __fixunsdfdi(double x)
{
    if (!(x > 0.0)) return 0;
    if (x >= 18446744073709551616.0) return ~(uint64_t)0;
    uint32_t hi = (uint32_t)(x / 4294967296.0);
    uint32_t lo = (uint32_t)(x - (double)hi * 4294967296.0);
    return ((uint64_t)hi << 32) | lo;
}
int64_t __divdi3(int64_t a, int64_t b)
{
    uint64_t ua = a < 0 ? 0u - (uint64_t)a : (uint64_t)a;
    uint64_t ub = b < 0 ? 0u - (uint64_t)b : (uint64_t)b;
    uint64_t q = __udivdi3(ua, ub);
    return ((a < 0) != (b < 0)) ? -(int64_t)q : (int64_t)q;
}
int64_t __moddi3(int64_t a, int64_t b) { return a - __divdi3(a, b) * b; }
