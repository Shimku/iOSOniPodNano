// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The recompiler writes ARM code and must then make the instruction cache
 * see it. gpSP calls __clear_cache(); the bare-metal GCC we build with treats
 * that as its builtin and, with no OS to ask, emits nothing, which would leave stale
 * instructions on the iPod's Cortex-A8. This one asks Linux, like glibc's:
 * the ARM-private cacheflush system call. gpsp-nano7.patch points gpSP's
 * call at this function. (NanoEmu has no caches, so only
 * the count printed at the end shows it in the tests.)
 */
extern unsigned long nano7_cache_syncs;

void nano7_clear_cache(void *beg, void *end);

void nano7_clear_cache(void *beg, void *end)
{
	register unsigned long r0 __asm__("r0") = (unsigned long)beg;
	register unsigned long r1 __asm__("r1") = (unsigned long)end;
	register unsigned long r2 __asm__("r2") = 0;
	register unsigned long r7 __asm__("r7") = 0xf0002;	/* __ARM_NR_cacheflush */

	__asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
	nano7_cache_syncs++;
}
