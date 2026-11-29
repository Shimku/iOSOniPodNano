// SPDX-License-Identifier: GPL-2.0-only
/*
 * /dev/log/{main,system,radio,events} for old Android user space (the
 * staging logger left Linux in 3.x). liblog writes each message as
 * priority byte, tag, NUL, text, NUL. This driver keeps nothing: text
 * logs at or above logger_lite.min (default 5 = warning) go to the kernel
 * log as "tag: text"; the binary events log is dropped. There is no
 * logcat (reads return 0).
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/printk.h>
#include <linux/uio.h>

static int min = 5;
module_param(min, int, 0644);

static ssize_t log_write_iter(struct kiocb *iocb, struct iov_iter *from)
{
	struct miscdevice *m = iocb->ki_filp->private_data;
	size_t len = iov_iter_count(from);
	char buf[320];
	size_t n = min_t(size_t, len, sizeof(buf) - 1);
	char *tag, *msg, *end;
	int prio;

	if (!strcmp(m->name, "log_events")) {
		iov_iter_advance(from, len);
		return len;
	}
	if (copy_from_iter(buf, n, from) != n)
		return -EFAULT;
	iov_iter_advance(from, len - n);
	buf[n] = 0;
	prio = buf[0];
	if (n < 2 || prio < min)
		return len;
	tag = buf + 1;
	msg = tag + strnlen(tag, n - 1) + 1;
	if (msg >= buf + n)
		msg = buf + n;
	end = msg + strnlen(msg, buf + n - msg);
	while (end > msg && (end[-1] == '\n' || end[-1] == '\r'))
		*--end = 0;
	printk("%s%c/%s: %s\n", prio >= 6 ? KERN_ERR : prio == 5 ? KERN_WARNING : KERN_INFO,
	       /* liblog: 2 verbose, 3 debug, 4 info, 5 warn, 6 error, 7 fatal */
	       "??VDIWEFS"[clamp(prio, 0, 8)], tag, msg);
	return len;
}

static ssize_t log_read(struct file *f, char __user *b, size_t n, loff_t *p)
{
	return 0;
}

static const struct file_operations log_fops = {
	.owner = THIS_MODULE,
	.write_iter = log_write_iter,
	.read = log_read,
};

#define LOGDEV(n, m) { .minor = m, .name = "log_" #n, .fops = &log_fops, .mode = 0666 }
/* fixed minors below 256, see binder.c (old 16-bit makedev in Android 1.x-2.2) */
static struct miscdevice logs[] = { LOGDEV(main, 52), LOGDEV(system, 55), LOGDEV(radio, 54), LOGDEV(events, 53) };

static int __init logger_lite_init(void)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(logs); i++) {
		ret = misc_register(&logs[i]);
		if (ret)
			return ret;
	}
	return 0;
}
device_initcall(logger_lite_init);
