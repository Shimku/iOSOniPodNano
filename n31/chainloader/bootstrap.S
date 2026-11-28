.syntax unified
.cpu cortex-a5
.thumb
.section .text
.global _start
.thumb_func
_start:
    push {r4, r5, r6, lr}
    ldr r4, =0x086c9d64      /* 32-byte control block: [fn, a0, a1, faddr, flen, magic, ret, cpsr] */
    mrs r0, cpsr
    str r0, [r4, #28]
    ldr r0, [r4, #12]        /* flush_addr */
    cbz r0, .Lcall
    ldr r1, [r4, #16]        /* flush_len */
    movw r12, #7
    svc #70
.Lcall:
    ldr r5, [r4, #0]         /* fn */
    ldr r0, [r4, #4]         /* arg0 */
    ldr r1, [r4, #8]         /* arg1 */
    blx r5
    str r0, [r4, #24]        /* ret */
    ldr r1, =0x42535431      /* "BST1" */
    str r1, [r4, #20]        /* magic */
    mov r0, r4
    movs r1, #32
    movw r12, #7
    svc #70
    pop {r4, r5, r6, pc}
    .ltorg
