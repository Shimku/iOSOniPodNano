// SPDX-License-Identifier: GPL-2.0-only
/*
 * LDRD (register) whose offset register is also a destination, such as
 * "ldrd r0, r1, [r3, r1]". ARMv5TE cores ran it (the offset is read before
 * the loads); ARMv7 calls it UNPREDICTABLE and the iPod nano 7G's
 * Cortex-A5 raises an undefined-instruction exception. Dalvik in the
 * Android 1.6 SDK image (ARMv5) has it in its iget-wide-quick handler
 * (libdvm.so +0x12298): on an iPod zygote died of SIGILL there at its
 * first 64-bit field read, again and again (3 Dec 2026, a photo of the
 * crash dump). QEMU runs the instruction as ARMv5 did, so the emulator did
 * not show it until NanoEmu's a5-ldrd-overlap patch.
 *
 * This hook does what ARMv5 did, for exactly that case: user mode, ARM
 * state, LDRD with a register offset, Rt even and below r14, Rm equal to
 * Rt or Rt + 1, Rn and Rm not the PC, and no write-back into Rt or Rt + 1.
 * Anything else stays undefined (SIGILL).
 */
#include <linux/init.h>
#include <linux/printk.h>
#include <linux/ptrace.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/uaccess.h>
#include <asm/opcodes.h>
#include <asm/traps.h>

static int armv5_ldrd(struct pt_regs *regs, unsigned int instr)
{
	unsigned int rn = (instr >> 16) & 15, rt = (instr >> 12) & 15, rm = instr & 15;
	bool pre = instr & BIT(24), up = instr & BIT(23), wb = !pre || (instr & BIT(21));
	u32 base, off, addr, lo, hi;

	if (rm != rt && rm != rt + 1)
		return 1;
	if ((rt & 1) || rt >= 14 || rn == 15 || rm == 15)
		return 1;
	if (wb && (rn == rt || rn == rt + 1))
		return 1;

	switch (arm_check_condition(instr, regs->ARM_cpsr)) {
	case ARM_OPCODE_CONDTEST_PASS:
		break;
	case ARM_OPCODE_CONDTEST_FAIL:
		regs->ARM_pc += 4;	/* not executed: go on to the next one */
		return 0;
	default:
		return 1;
	}

	base = regs->uregs[rn];
	off = regs->uregs[rm];
	addr = pre ? (up ? base + off : base - off) : base;
	if (addr & 3) {
		force_sig_fault(SIGBUS, BUS_ADRALN, (void __user *)addr);
		return 0;
	}
	if (get_user(lo, (u32 __user *)addr) || get_user(hi, (u32 __user *)(addr + 4))) {
		force_sig_fault(SIGSEGV, SEGV_MAPERR, (void __user *)addr);
		return 0;
	}
	if (wb)
		regs->uregs[rn] = up ? base + off : base - off;
	regs->uregs[rt] = lo;
	regs->uregs[rt + 1] = hi;
	regs->ARM_pc += 4;
	pr_info_once("armv5_ldrd: \"%s\" (%d) uses an ARMv5 ldrd at %08lx; emulated\n",
		     current->comm, task_pid_nr(current), regs->ARM_pc - 4);
	return 0;
}

/* LDRD (register), A1: cond 000P U0W0 Rn Rt 0000 1101 Rm */
static struct undef_hook armv5_ldrd_hook = {
	.instr_mask	= 0x0e500ff0,
	.instr_val	= 0x000000d0,
	.cpsr_mask	= MODE_MASK | PSR_T_BIT,
	.cpsr_val	= USR_MODE,
	.fn		= armv5_ldrd,
};

static int __init armv5_ldrd_init(void)
{
	register_undef_hook(&armv5_ldrd_hook);
	return 0;
}
core_initcall(armv5_ldrd_init);
