/*
 * nanort start-up: entered from the xboot stub (n31/xboot/stub.S) in SVC
 * mode, MMU and caches off, IRQ/FIQ masked, r0 = boot_args physical address.
 *
 * Sets up the vector table, a stack, a flat 1 MiB-section MMU map (DRAM
 * cacheable, everything else device memory), turns on the caches and VFP,
 * clears .bss and calls nanort_main(boot_args).
 */
    .syntax unified
    .arm
    .section .text.entry, "ax"
    .global _start
_start:
    cpsid   if
    mov     r11, r0                     /* keep boot_args */

    ldr     sp, =__stack_top

    /* vectors */
    ldr     r0, =vectors
    mcr     p15, 0, r0, c12, c0, 0      /* VBAR */

    /* clear .bss */
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    /* translation table: 4096 x 1 MiB sections */
    ldr     r0, =NANORT_TTB
    mov     r1, #0
2:  lsl     r2, r1, #20                 /* section base */
    cmp     r1, #0x080
    blo     3f
    cmp     r1, #0x0c0
    bhs     3f
    /* DRAM 0x08000000..0x0bffffff: normal, write-back write-allocate
       (TEX=001 C=1 B=1), AP=11, section */
    ldr     r3, =0x00001c0e
    b       4f
3:  /* everything else: shareable device (TEX=000 C=0 B=1), AP=11, XN */
    ldr     r3, =0x00000c16
4:  orr     r2, r2, r3
    str     r2, [r0, r1, lsl #2]
    add     r1, r1, #1
    cmp     r1, #4096
    blo     2b

    dsb     sy
    mcr     p15, 0, r0, c2, c0, 0       /* TTBR0 (non-cacheable walks) */
    mov     r1, #0
    mcr     p15, 0, r1, c2, c0, 2       /* TTBCR = 0 */
    mvn     r1, #0
    mcr     p15, 0, r1, c3, c0, 0       /* DACR: manager everywhere */
    mov     r1, #0
    mcr     p15, 0, r1, c8, c7, 0       /* TLBIALL */
    mcr     p15, 0, r1, c7, c5, 0       /* ICIALLU */
    dsb     sy
    isb     sy

    /* invalidate the data cache before turning it on */
    bl      nanort_dcache_inval_all

    mrc     p15, 0, r1, c1, c0, 0
    orr     r1, r1, #0x1                /* M */
    orr     r1, r1, #0x4                /* C */
    orr     r1, r1, #0x800              /* Z (branch prediction) */
    orr     r1, r1, #0x1000             /* I */
    bic     r1, r1, #0x2                /* A off: unaligned access allowed */
    bic     r1, r1, #0x2000             /* V off: vectors via VBAR */
    mcr     p15, 0, r1, c1, c0, 0
    isb     sy

    /* VFP: CP10/CP11 full access, then FPEXC.EN */
    mrc     p15, 0, r1, c1, c0, 2
    orr     r1, r1, #(0xf << 20)
    mcr     p15, 0, r1, c1, c0, 2
    isb     sy
    mov     r1, #0x40000000
    vmsr    fpexc, r1

    mov     r0, r11
    bl      nanort_main
5:  wfi
    b       5b

/* Invalidate the whole L1 data cache by set/way (geometry from CCSIDR). */
    .global nanort_dcache_inval_all
nanort_dcache_inval_all:
    push    {r4-r7}
    mov     r0, #0
    mcr     p15, 2, r0, c0, c0, 0       /* CSSELR = L1 D */
    isb
    mrc     p15, 1, r0, c0, c0, 0       /* CCSIDR */
    and     r1, r0, #7
    add     r1, r1, #4                  /* log2(line bytes) */
    ubfx    r2, r0, #3, #10             /* ways - 1 */
    ubfx    r3, r0, #13, #15            /* sets - 1 */
    clz     r4, r2                      /* way shift */
6:  mov     r5, r3
7:  lsl     r6, r2, r4
    lsl     r7, r5, r1
    orr     r6, r6, r7
    mcr     p15, 0, r6, c7, c6, 2       /* DCISW */
    subs    r5, r5, #1
    bge     7b
    subs    r2, r2, #1
    bge     6b
    dsb     sy
    pop     {r4-r7}
    bx      lr

    .balign 32
vectors:
    b       _start                      /* reset */
    b       exc_undef
    b       exc_swi
    b       exc_pabt
    b       exc_dabt
    b       .
    b       exc_irq
    b       exc_fiq

exc_undef:  mov r0, #1; b exc_common
exc_swi:    mov r0, #2; b exc_common
exc_pabt:   mov r0, #3; b exc_common
exc_dabt:   mov r0, #4; b exc_common
exc_irq:    mov r0, #6; b exc_common
exc_fiq:    mov r0, #7; b exc_common
exc_common:
    mov     r1, lr
    ldr     sp, =__exc_stack_top
    bl      nanort_exception
8:  wfi
    b       8b
    .ltorg
