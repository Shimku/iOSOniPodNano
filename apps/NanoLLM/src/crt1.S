/* Minimal crt1 for an iPhone OS 3.1 armv6 main executable (LC_UNIXTHREAD).
 * dyld jumps here with the kernel's stack: argc, argv[], 0, envp[], 0, apple[]. */
    .text
    .align 2
    .globl start
start:
    ldr     r0, [sp]            @ argc
    add     r1, sp, #4          @ argv
    add     r4, r0, #1
    add     r2, r1, r4, lsl #2  @ envp
    mov     r3, r2
1:  ldr     r4, [r3], #4        @ skip envp to reach apple[]
    cmp     r4, #0
    bne     1b
    bic     sp, sp, #7          @ 8-byte align for AAPCS
    bl      _main
    b       _exit
