/* Shared N31 chainload helpers — see chainload.h.
 * Hardware-verified ARMv7 cache/MMU teardown and takeover sequences.
 */
#include "chainload.h"
#include "stub_arm.h"

uint32_t cl_crc32(const uint8_t *p, uint32_t len)
{
    uint32_t c = 0xffffffffu;

    for (uint32_t i = 0; i < len; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xedb88320u & (-(int32_t)(c & 1u)));
    }
    return ~c;
}

void cl_flush_range(uint32_t addr, uint32_t size)
{
    register uint32_t sel __asm__("r12") = 7;
    register uint32_t a __asm__("r0") = addr;
    register uint32_t s __asm__("r1") = size;

    __asm__ volatile("svc #70" : "+r"(sel), "+r"(a), "+r"(s) : : "memory");
}

void cl_dcache_flush_all(struct cl_cacheinfo *ci)
{
    uint32_t clidr;

    __asm__ volatile("mrc p15, 1, %0, c0, c0, 1" : "=r"(clidr));
    if (ci) {
        ci->clidr = clidr;
        ci->ccsidr[0] = 0xdeadbeefu;
        ci->ccsidr[1] = 0xdeadbeefu;
        ci->ccsidr[2] = 0xdeadbeefu;
    }

    uint32_t loc = (clidr >> 21) & 7u;
    for (uint32_t lvl = 0; lvl < loc; lvl++) {
        uint32_t type = (clidr >> (lvl * 3)) & 7u;
        if (type != 2u && type != 3u && type != 4u)
            continue;
        uint32_t sel = lvl << 1;
        __asm__ volatile("mcr p15, 2, %0, c0, c0, 0" :: "r"(sel));
        uint32_t ccsidr;
        __asm__ volatile("mrc p15, 1, %0, c0, c0, 0" : "=r"(ccsidr));
        if (ci && lvl < 3u)
            ci->ccsidr[lvl] = ccsidr;

        uint32_t lsz   = (ccsidr & 7u) + 4u;
        uint32_t nsets = ((ccsidr >> 13) & 0x7fffu) + 1u;
        uint32_t nways = ((ccsidr >> 3) & 0x3ffu) + 1u;
        uint32_t wsh = 0, v = nways - 1u;
        while (v) { wsh++; v >>= 1; }
        wsh = 32u - wsh;
        for (uint32_t s = 0; s < nsets; s++)
            for (uint32_t w = 0; w < nways; w++) {
                uint32_t sw = ((lvl & 7u) << 1) | (s << lsz) | (w << wsh);
                __asm__ volatile("mcr p15, 0, %0, c7, c14, 2" :: "r"(sw));
            }
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

uint32_t cl_cpacr_clear_d32(void)
{
    uint32_t cp;

    __asm__ volatile("mrc p15, 0, %0, c1, c0, 2" : "=r"(cp));
    cp &= ~(3u << 30);                       /* D32DIS, ASEDIS */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 2" :: "r"(cp) : "memory");
    __asm__ volatile("isb" ::: "memory");
    return cp;
}

void cl_mmu_icache_off(void)
{
    uint32_t sctlr;

    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr &= ~(1u | (1u << 2) | (1u << 12)); /* M, C, I */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0" :: "r"(sctlr) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0) : "memory"); /* ICIALLU */
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 6" :: "r"(0) : "memory"); /* BPIALL */
    __asm__ volatile("isb" ::: "memory");
}

__attribute__((noreturn))
void cl_copy_and_jump(uint32_t dst, const void *src, uint32_t size)
{
    uint32_t *d = (uint32_t *)(uintptr_t)dst;
    const uint32_t *s = (const uint32_t *)src;

    for (uint32_t i = 0; i < (size + 3u) / 4u; i++)
        d[i] = s[i];
    __asm__ volatile("dsb sy" ::: "memory");
    __asm__ volatile("isb" ::: "memory");
    ((void (*)(void))(uintptr_t)dst)();
    __builtin_unreachable();
}

uint32_t cl_svc7_call(uint32_t magic)
{
    register uint32_t sel __asm__("r12") = 7;
    register uint32_t a __asm__("r0") = 0;
    register uint32_t m __asm__("r1") = magic;

    __asm__ volatile("svc #70"
                     : "+r"(sel), "+r"(a), "+r"(m)
                     :
                     : "r2", "r3", "cc", "memory");
    return a;
}

void cl_stub_prepare(uint32_t *dst, uint32_t orig, void (*takeover)(void))
{
    for (unsigned int i = 0; i < CLD_STUB_WORDS + 3; i++)
        dst[i] = cld_stub[i];
    dst[CLD_ORIG_IDX] = orig;
    dst[CLD_TAKEOVER_IDX] = ((uint32_t)(uintptr_t)takeover) | 1u;
}
