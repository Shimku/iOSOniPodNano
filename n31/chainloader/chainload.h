/* Shared N31 chainload primitives: the svc-table escalation stub, the set/way
 * D-cache flush, the CPACR/SCTLR teardown, and the copy-and-jump.
 */
#ifndef N31_CHAINLOAD_H
#define N31_CHAINLOAD_H

#include <stdint.h>

/* Target-specific RetailOS 1.1.2 memory & syscall table constants.
 * CL_SEL7_SLOT's original handler address is always read dynamically at runtime
 * so the stub remains agnostic to pre-flash vs untethered RetailOS builds. */

#define CL_STUB_BYTES  44u               /* 8 words + MAGIC + ORIG + TAKEOVER in stub_arm.h */

#define CL_UB_DST      0x08000000u
#define CL_SDRAM_END   0x0c000000u
#define CL_JT_ADDR     0x08917714u       /* RetailOS 1.1.2 svc #70 service jump table */
#define CL_SEL7_SLOT   (CL_JT_ADDR + 7u * 4u)
#define CL_CALL_MAGIC  0x31424352u       /* must match the staged stub literal */

struct cl_cacheinfo {
    uint32_t clidr;
    uint32_t ccsidr[3];                  /* absent levels stay 0xdeadbeef */
};

uint32_t cl_crc32(const uint8_t *p, uint32_t len);

/* svc #70 selector 7 (the OS's own D-cache clean service) over [addr, addr+size). */
void cl_flush_range(uint32_t addr, uint32_t size);

/* Whole-D-cache clean+invalidate by set/way.  Fills *ci when non-NULL. */
void cl_dcache_flush_all(struct cl_cacheinfo *ci);

/* Clear CPACR.D32DIS/ASEDIS and return the previous value. */
uint32_t cl_cpacr_clear_d32(void);

/* SCTLR.M/C/I off, D-cache already flushed, I-cache + BTB invalidated. */
void cl_mmu_icache_off(void);

/* Copy size bytes (word-rounded) to dst, then jump. Never returns. */
__attribute__((noreturn))
void cl_copy_and_jump(uint32_t dst, const void *src, uint32_t size);

/* Call the patched selector-7 entry with the magic in r1; returns r0. */
uint32_t cl_svc7_call(uint32_t magic);

/* Fill a stub page: template words + ORIG + takeover() address (Thumb bit). */
void cl_stub_prepare(uint32_t *dst, uint32_t orig, void (*takeover)(void));

#endif /* N31_CHAINLOAD_H */
