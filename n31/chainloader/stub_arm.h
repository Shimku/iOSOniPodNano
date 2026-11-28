/* Magic-gated ARM svc #70 selector-7 escalation stub.
 * Passes every call whose r1 != MAGIC straight to the original handler (ORIG),
 * and tail-calls takeover() (Thumb) when r1 == MAGIC.
 */
#ifndef N31_STUB_ARM_H
#define N31_STUB_ARM_H

#include <stdint.h>

#define CLD_STUB_WORDS 8
#define CLD_ORIG_IDX 9
#define CLD_TAKEOVER_IDX 10
static const uint32_t cld_stub[CLD_STUB_WORDS + 3] = {
    0xe59f2018u, /* ldr r2, =MAGIC */
    0xe1510002u, /* cmp r1, r2 */
    0x159ff014u, /* ldrne pc, =ORIG */
    0xe92d4008u, /* stmdb sp!, {r3, lr} */
    0xe59f3010u, /* ldr r3, =TAKEOVER */
    0xe12fff33u, /* blx r3 */
    0xe8bd4008u, /* ldmia sp!, {r3, lr} */
    0xe12fff1eu, /* bx lr */
    0x31424352u, /* .word MAGIC */
    0x00000000u, /* .word ORIG */
    0x00000000u, /* .word TAKEOVER */
};

#endif /* N31_STUB_ARM_H */
