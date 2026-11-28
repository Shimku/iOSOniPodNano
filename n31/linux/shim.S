/*
 * Linux entry for the xboot handoff. The stub (n31/xboot/stub.S) has copied
 * the regions and jumps here in SVC mode, MMU and caches off, IRQ/FIQ off.
 * shim_check() (shim.c) checks the bundle; then Linux gets r0 = 0,
 * r1 = ~0 (no machine number: a device tree is used), r2 = device tree.
 */
    .syntax unified
    .arm
    .section .text.entry, "ax"
    .global _start
_start:
    cpsid   aif
    ldr     sp, =SHIM_STACK
    mrc     p15, 0, r0, c1, c0, 0
    orr     r0, r0, #0x1000             /* I-cache on (allowed at Linux entry) */
    mcr     p15, 0, r0, c1, c0, 0
    isb
    bl      shim_check                  /* returns only if the bundle is good */
    mov     r0, #0
    mvn     r1, #0
    ldr     r2, =DTB_PA
    ldr     r3, =ZIMAGE_PA
    bx      r3
    .ltorg
