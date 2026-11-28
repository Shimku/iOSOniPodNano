/*
 * Linux entry for the xboot handoff. The stub (n31/xboot/stub.S) has copied
 * the regions and jumps here in SVC mode, MMU and caches off, IRQ/FIQ off,
 * with r0 = boot_args (not used). Linux wants r0 = 0, r1 = ~0 (machine type
 * unused with a device tree), r2 = device tree address.
 */
    .syntax unified
    .arm
    .section .text.entry, "ax"
    .global _start
_start:
    cpsid   aif
    mov     r0, #0
    mvn     r1, #0
    ldr     r2, =DTB_PA
    ldr     r3, =ZIMAGE_PA
    bx      r3
    .ltorg
