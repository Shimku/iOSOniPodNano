/*
 * xboot/stub.S -- Position-independent ARMv7 N31 XNU loader stub.
 *
 * Entered at bundle base (0x09e00000 in U-Boot DFU and NanoEmu) in ARM SVC mode.
 * Reads XBOT header at +0x200, copies kernel/boot_args/DT/ramdisk segments to
 * their physical addresses, zeroes BSS and the 16 KiB topOfKernelData L1 TTB,
 * flushes I-cache/TLB, and jumps to XNU _start(bootArgsPA).
 */
    .syntax unified
    .arm
    .section .text.entry, "ax"
    .global _xboot_start

_xboot_start:
    cpsid   if                      /* Disable IRQ & FIQ */
    mrs     r0, cpsr
    bic     r0, r0, #0x1f
    orr     r0, r0, #0xd3           /* SVC mode, IRQ+FIQ masked */
    msr     cpsr_c, r0

    /* Capture our actual load address in r10 */
    adr     r10, _xboot_start

    /* Clear MMU, D-cache, I-cache, Branch predictor bits cleanly */
    mrc     p15, 0, r0, c1, c0, 0
    bic     r0, r0, #0x0005         /* Clear M (bit 0) and C (bit 2) */
    bic     r0, r0, #0x1000         /* Clear I (bit 12) */
    mcr     p15, 0, r0, c1, c0, 0
    dsb     sy
    isb     sy

    /* Invalidate I-cache, BTB, TLB */
    mov     r0, #0
    mcr     p15, 0, r0, c7, c5, 0   /* ICIALLU */
    mcr     p15, 0, r0, c7, c5, 6   /* BPIALL */
    mcr     p15, 0, r0, c8, c7, 0   /* TLBIALL */
    dsb     sy
    isb     sy

    /* Reset NLOG header at 0x0bf00000 */
    ldr     r1, =0x0bf00000
    ldr     r2, =0x474f4c4e         /* "NLOG" */
    str     r2, [r1, #0]
    mov     r2, #0
    str     r2, [r1, #4]

    /* Say hello on UART3 (0x3dd00000) */
    adr     r0, msg_banner
    bl      uart_puts

    /* Header sits at _xboot_start + 0x400 */
    add     r9, r10, #0x400
    ldr     r0, [r9, #0]            /* magic */
    ldr     r1, =0x544f4258         /* "XBOT" */
    cmp     r0, r1
    bne     bad_magic

    ldr     r4, [r9, #16]           /* num_regions */
    add     r5, r9, #20             /* region table ptr */

region_loop:
    cmp     r4, #0
    beq     regions_done
    ldr     r0, [r5, #0]            /* dst_pa */
    ldr     r1, [r5, #4]            /* src_off */
    ldr     r2, [r5, #8]            /* copy_len */
    ldr     r3, [r5, #12]           /* zero_len */
    add     r1, r10, r1             /* src_pa */

    /* Word copy loop */
copy_words:
    cmp     r2, #4
    blt     copy_bytes
    ldr     r6, [r1], #4
    str     r6, [r0], #4
    sub     r2, r2, #4
    b       copy_words

copy_bytes:
    cmp     r2, #0
    beq     zero_words
    ldrb    r6, [r1], #1
    strb    r6, [r0], #1
    sub     r2, r2, #1
    b       copy_bytes

    /* Zero BSS / padding */
zero_words:
    mov     r6, #0
zero_w_loop:
    cmp     r3, #4
    blt     zero_b_loop
    str     r6, [r0], #4
    sub     r3, r3, #4
    b       zero_w_loop

zero_b_loop:
    cmp     r3, #0
    beq     next_region
    strb    r6, [r0], #1
    sub     r3, r3, #1
    b       zero_b_loop

next_region:
    add     r5, r5, #16
    sub     r4, r4, #1
    b       region_loop

regions_done:
    /* Zero 16 KiB at topOfKernelData for locore.s initial L1 TTB */
    ldr     r0, [r9, #12]           /* top_pa */
    mov     r2, #0x4000
    mov     r6, #0
zero_ttb:
    str     r6, [r0], #4
    subs    r2, r2, #4
    bne     zero_ttb

    /* Flush I-cache, BTB, TLB and serialize */
    mov     r0, #0
    mcr     p15, 0, r0, c7, c5, 0
    mcr     p15, 0, r0, c7, c5, 6
    mcr     p15, 0, r0, c8, c7, 0
    dsb     sy
    isb     sy

    adr     r0, msg_jump
    bl      uart_puts

    /* Jump to XNU _start(bootArgsPA) */
    ldr     r3, [r9, #4]            /* entry_pa */
    ldr     r0, [r9, #8]            /* bootargs_pa */
    mov     r1, #0
    mov     r2, #0
    bx      r3

bad_magic:
    adr     r0, msg_bad
    bl      uart_puts
hang:
    wfi
    b       hang

/* uart_puts(r0 = char *) -- clobbers r0, r1, r2, r3 */
uart_puts:
    ldr     r1, =0x3dd00000
1:
    ldrb    r2, [r0], #1
    cmp     r2, #0
    bxeq    lr
    mov     r3, #4096
2:
    ldr     r12, [r1, #0x18]        /* UFSTAT */
    tst     r12, #(1 << 9)          /* TX FIFO full */
    beq     3f
    subs    r3, r3, #1
    bne     2b
3:
    str     r2, [r1, #0x20]         /* UTXH */
    b       1b

msg_banner:
    .asciz  "[xboot] N31 XNU loader starting\r\n"
msg_jump:
    .asciz  "[xboot] payloads staged, jumping to XNU _start\r\n"
msg_bad:
    .asciz  "[xboot] ERROR: bad XBOT magic!\r\n"
    .ltorg
