// SPDX-License-Identifier: GPL-2.0-only
/*
 * Android 1.5 to 2.2 SDK images are built for ARMv5 (armeabi). Their bionic
 * reads the thread pointer straight from 0xffff0ff0, the word the kernel
 * keeps up to date only on CPUs without a TLS register (see set_tls() in
 * asm/tls.h: "Expect your app to break eventually if you do so"). On the
 * nano's Cortex-A5 that word stays 0 and every process dies in libc's
 * first constructor. This keeps the word equal to the running thread's
 * TLS value: on every switch here, and in set_tls() (asm/tls.h patch).
 * Uniprocessor only (one word for the one CPU).
 */
#include <linux/init.h>
#include <linux/notifier.h>
#include <asm/thread_notify.h>

extern void *vectors_page;

static int tls_mirror_switch(struct notifier_block *nb, unsigned long cmd, void *t)
{
	struct thread_info *ti = t;

	if (cmd == THREAD_NOTIFY_SWITCH)
		((unsigned int *)vectors_page)[0xff0 / 4] = ti->tp_value[0];
	return NOTIFY_DONE;
}

static struct notifier_block tls_mirror_nb = { .notifier_call = tls_mirror_switch };

static int __init tls_mirror_init(void)
{
	thread_register_notifier(&tls_mirror_nb);
	return 0;
}
core_initcall(tls_mirror_init);
