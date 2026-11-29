@ SPDX-License-Identifier: GPL-2.0-or-later
@ nano7-check.gba start-up: the cartridge header (no Nintendo logo: the
@ emulator's open BIOS does not check it), then copy .data, clear .bss,
@ set the stacks and call main in Thumb.
	.section .header, "ax"
	.arm
	.global _start
_start:
	b	start
	.fill	156, 1, 0		@ logo area: left empty
	.ascii	"NANO7 CHECK "		@ 0xA0 title (12)
	.ascii	"NCHK"			@ 0xAC game code
	.ascii	"00"			@ 0xB0 maker
	.byte	0x96, 0, 0		@ 0xB2 fixed value, unit, device
	.fill	7, 1, 0			@ 0xB5 reserved
	.byte	0			@ 0xBC version
	.byte	0			@ 0xBD complement (fixed by gbafix.py)
	.byte	0, 0			@ 0xBE reserved
start:
	mov	r0, #0x12		@ IRQ mode stack
	msr	cpsr_c, r0
	ldr	sp, =0x03007fa0
	mov	r0, #0x1f		@ system mode stack
	msr	cpsr_c, r0
	ldr	sp, =0x03007f00
	ldr	r0, =__data_lma
	ldr	r1, =__data_start
	ldr	r2, =__data_end
1:	cmp	r1, r2
	ldrlt	r3, [r0], #4
	strlt	r3, [r1], #4
	blt	1b
	ldr	r1, =__bss_start
	ldr	r2, =__bss_end
	mov	r3, #0
2:	cmp	r1, r2
	strlt	r3, [r1], #4
	blt	2b
	ldr	r0, =main
	mov	lr, pc
	bx	r0
3:	b	3b
	.pool
