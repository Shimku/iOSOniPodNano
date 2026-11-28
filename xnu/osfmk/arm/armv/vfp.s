/*
 * Copyright 2013, winocm. <winocm@icloud.com>
 * All rights reserved.
 * 
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 * 
 *   Redistributions of source code must retain the above copyright notice, this
 *   list of conditions and the following disclaimer.
 * 
 *   Redistributions in binary form must reproduce the above copyright notice, this
 *   list of conditions and the following disclaimer in the documentation and/or
 *   other materials provided with the distribution.
 * 
 *   If you are going to use this software in any form that does not involve
 *   releasing the source to this project or improving it, let me know beforehand.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
 * ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * VFP initialization
 */

#include <platforms.h>
#include <arm/arch.h>
#include <arm/asm_help.h>

#define VFP_ENABLE   (1 << 30)
/**
 * init_vfp
 *
 * Enable the use of VFP/NEON. This just enables cp10/cp11.
 */
EnterARM(init_vfp)
    mrc     p15, 0, r0, c1, c0, 2
    mov     r1, #0xf00000
    orr     r0, r0, r1
#if defined(BOARD_CONFIG_QSD8250_LEO) || defined(BOARD_CONFIG_S5L8740_N31)
    /* Enable implemented d16..d31; preserve AdvancedSIMD-only ASEDIS31.
     * C readback still rejects unavailable access or a non-D32 MVFR0 bank. */
    bic     r0, r0, #(1 << 30)
#endif
    mcr     p15, 0, r0, c1, c0, 2
#if defined(BOARD_CONFIG_QSD8250_LEO) || defined(BOARD_CONFIG_S5L8740_N31)
    /* CPACR changes must be visible before subsequent VFP instructions. */
    isb     sy
#endif
#if defined(BOARD_CONFIG_S5L8740_N31)
    /* RetailOS / iOS.nanoapp may hand off with FPEXC.EN=1! Clear FPEXC=0 so
     * lazy VFP/NEON context switching traps on first use and saves/restores
     * d0..d31 + fpscr properly for every thread instead of leaking VFP_EN=1
     * with vfp_enable=0 across all threads! */
    mov     r1, #0
    vmsr    fpexc, r1
    isb     sy
#endif
    bx      lr

#ifdef BOARD_CONFIG_QSD8250_LEO
/* Actual privileged feature-register reads; no simulated capability values. */
EnterARM(ios7leo_read_fpsid)
    vmrs    r0, fpsid
    bx      lr

EnterARM(ios7leo_read_mvfr0)
    vmrs    r0, mvfr0
    bx      lr
#endif

/**
 * vfp_context_save
 *
 * Save the current VFP state.
 */
EnterARM(vfp_context_save)
    /* Set enable state so things don't move */
    vmrs    r2, fpexc
    mov     r1, #VFP_ENABLE
    vmsr    fpexc, r1
#ifdef BOARD_CONFIG_S5L8740_N31
    isb     sy
#endif
    
    /* Store registers */
    vstmia  r0, {d0-d15}
    add     r0, r0, #0x80
#ifdef BOARD_CONFIG_S5L8740_N31
    vmrs    r1, mvfr0
    and     r1, r1, #0xf
    cmp     r1, #2
    vstmiaeq r0, {d16-d31}
#else
    vstmia  r0, {d16-d31}
#endif
    add     r0, r0, #0x80
    
    /* Restore state */
    vmrs    r1, fpscr
    str     r1, [r0]
    vmsr    fpexc, r2
    bx      lr

/**
 * vfp_context_load
 *
 * Load the saved VFP state into the current registers.
 */
EnterARM(vfp_context_load)
    /* Set enable state so things don't move */
    vmrs    r2, fpexc
    mov     r1, #VFP_ENABLE
    vmsr    fpexc, r1
#ifdef BOARD_CONFIG_S5L8740_N31
    isb     sy
#endif
    
    /* Load registers */
    vldmia  r0, {d0-d15}
    add     r0, r0, #0x80
#ifdef BOARD_CONFIG_S5L8740_N31
    vmrs    r1, mvfr0
    and     r1, r1, #0xf
    cmp     r1, #2
    vldmiaeq r0, {d16-d31}
#else
    vldmia  r0, {d16-d31}
#endif
    add     r0, r0, #0x80
    
    /* Restore state */
    ldr     r1, [r0]
    vmsr    fpscr, r1
    vmsr    fpexc, r2
    
    /* end. */
    bx      lr

/**
 * vfp_enable_exception
 *
 * Enable/disable the exception state based on input boolean
 * value,
 */
EnterARM(vfp_enable_exception)
    /* Get current state */
    vmrs    r2, fpexc
    
    /* Check the value */
    cmp     r0, #0
    mov     r1, #0
    
    /* It's one, set the enable state */
    orrne   r1, r1, #VFP_ENABLE
    
    /* Set the value in FPEXC */
    vmsr    fpexc, r1
#ifdef BOARD_CONFIG_S5L8740_N31
    isb     sy
#endif
    
    /* Return the original state. */
    mov     r0, r2
    bx      lr

#ifdef BOARD_CONFIG_S5L8740_N31
EnterARM(n31_vfp_get_fpexc)
    vmrs    r0, fpexc
    bx      lr

EnterARM(n31_vfp_get_fpscr)
    vmrs    r0, fpscr
    bx      lr

EnterARM(n31_vfp_set_fpscr)
    vmsr    fpscr, r0
    bx      lr

/* uint32_t n31_vfp_scalar_f32_op(uint32_t op_id, uint32_t wd, uint32_t wn, uint32_t wm)
 * op_id: 0=vmla, 1=vmls, 2=vnmls, 3=vnmla, 4=vmul, 5=vnmul, 6=vadd, 7=vsub, 8=vdiv,
 *        9=vmov, 10=vabs, 11=vneg, 12=vsqrt */
EnterARM(n31_vfp_scalar_f32_op)
    vmov    s0, r1
    vmov    s1, r2
    vmov    s2, r3
    cmp     r0, #0
    beq     10f
    cmp     r0, #1
    beq     11f
    cmp     r0, #2
    beq     12f
    cmp     r0, #3
    beq     13f
    cmp     r0, #4
    beq     14f
    cmp     r0, #5
    beq     15f
    cmp     r0, #6
    beq     16f
    cmp     r0, #7
    beq     17f
    cmp     r0, #8
    beq     18f
    cmp     r0, #9
    beq     19f
    cmp     r0, #10
    beq     20f
    cmp     r0, #11
    beq     21f
    cmp     r0, #12
    beq     22f
    b       29f
10: vmla.f32  s0, s1, s2; b 29f
11: vmls.f32  s0, s1, s2; b 29f
12: vnmls.f32 s0, s1, s2; b 29f
13: vnmla.f32 s0, s1, s2; b 29f
14: vmul.f32  s0, s1, s2; b 29f
15: vnmul.f32 s0, s1, s2; b 29f
16: vadd.f32  s0, s1, s2; b 29f
17: vsub.f32  s0, s1, s2; b 29f
18: vdiv.f32  s0, s1, s2; b 29f
19: vmov.f32  s0, s2;     b 29f
20: vabs.f32  s0, s2;     b 29f
21: vneg.f32  s0, s2;     b 29f
22: vsqrt.f32 s0, s2
29: vmov    r0, s0
    bx      lr

/* void n31_vfp_scalar_f64_op(uint32_t op_id, uint32_t *d_pair, const uint32_t *n_pair, const uint32_t *m_pair) */
EnterARM(n31_vfp_scalar_f64_op)
    vldr    d0, [r1]
    vldr    d1, [r2]
    vldr    d2, [r3]
    cmp     r0, #0
    beq     30f
    cmp     r0, #1
    beq     31f
    cmp     r0, #2
    beq     32f
    cmp     r0, #3
    beq     33f
    cmp     r0, #4
    beq     34f
    cmp     r0, #5
    beq     35f
    cmp     r0, #6
    beq     36f
    cmp     r0, #7
    beq     37f
    cmp     r0, #8
    beq     38f
    cmp     r0, #9
    beq     39f
    cmp     r0, #10
    beq     40f
    cmp     r0, #11
    beq     41f
    cmp     r0, #12
    beq     42f
    b       49f
30: vmla.f64  d0, d1, d2; b 49f
31: vmls.f64  d0, d1, d2; b 49f
32: vnmls.f64 d0, d1, d2; b 49f
33: vnmla.f64 d0, d1, d2; b 49f
34: vmul.f64  d0, d1, d2; b 49f
35: vnmul.f64 d0, d1, d2; b 49f
36: vadd.f64  d0, d1, d2; b 49f
37: vsub.f64  d0, d1, d2; b 49f
38: vdiv.f64  d0, d1, d2; b 49f
39: vmov.f64  d0, d2;     b 49f
40: vabs.f64  d0, d2;     b 49f
41: vneg.f64  d0, d2;     b 49f
42: vsqrt.f64 d0, d2
49: vstr    d0, [r1]
    bx      lr
#endif
