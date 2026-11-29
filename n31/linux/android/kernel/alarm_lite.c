// SPDX-License-Identifier: GPL-2.0-only
/*
 * /dev/alarm for Android 1.x to 4.4 (the staging alarm driver left Linux;
 * 5.0 and later use timerfd). Same ioctls as the staging driver, with the
 * 32-bit struct timespec of that user space: AlarmManagerService sets and
 * waits for alarms, SystemClock reads the elapsed real time. Alarms do not
 * wake the iPod from sleep (there is no suspend in this kernel).
 */
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/spinlock.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

enum { RTC_WAKEUP, RTC, ELAPSED_WAKEUP, ELAPSED, SYSTEMTIME, NTYPES };

struct ts32 { s32 tv_sec, tv_nsec; };

#define A_CLEAR(t)		_IO('a', 0 | ((t) << 4))
#define A_WAIT			_IO('a', 1)
#define A_IOW(c, t)		_IOW('a', (c) | ((t) << 4), struct ts32)
#define A_SET(t)		A_IOW(2, t)
#define A_SET_AND_WAIT(t)	A_IOW(3, t)
#define A_GET_TIME(t)		A_IOW(4, t)
#define A_SET_RTC		_IOW('a', 5, struct ts32)
#define A_BASE(cmd)		((cmd) & ~(_IOC(0, 0, 0xf0, 0)))
#define A_TYPE(cmd)		(_IOC_NR(cmd) >> 4)

static struct hrtimer timers[NTYPES];
static u32 pending;
static DEFINE_SPINLOCK(lock);
static DECLARE_WAIT_QUEUE_HEAD(waitq);

static enum hrtimer_restart fired(struct hrtimer *t)
{
	unsigned long f;

	spin_lock_irqsave(&lock, f);
	pending |= BIT(t - timers);
	spin_unlock_irqrestore(&lock, f);
	wake_up_interruptible(&waitq);
	return HRTIMER_NORESTART;
}

static struct timespec64 now(int type)
{
	struct timespec64 ts;

	if (type == RTC || type == RTC_WAKEUP)
		ktime_get_real_ts64(&ts);
	else if (type == SYSTEMTIME)
		ktime_get_ts64(&ts);
	else
		ktime_get_boottime_ts64(&ts);
	return ts;
}

static long do_wait(void)
{
	unsigned long f;
	long ret;

	if (wait_event_interruptible(waitq, READ_ONCE(pending)))
		return -ERESTARTSYS;
	spin_lock_irqsave(&lock, f);
	ret = pending;
	pending = 0;
	spin_unlock_irqrestore(&lock, f);
	return ret;
}

static long alarm_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int type = A_TYPE(cmd);
	struct ts32 t;
	struct timespec64 ts;
	unsigned long f;

	if (type >= NTYPES)
		return -EINVAL;
	switch (A_BASE(cmd)) {
	case A_CLEAR(0):
		if (type == SYSTEMTIME)
			return -EINVAL;
		hrtimer_cancel(&timers[type]);
		spin_lock_irqsave(&lock, f);
		pending &= ~BIT(type);
		spin_unlock_irqrestore(&lock, f);
		return 0;
	case A_SET(0):
	case A_SET_AND_WAIT(0):
		if (type == SYSTEMTIME)
			return -EINVAL;
		if (copy_from_user(&t, (void __user *)arg, sizeof(t)))
			return -EFAULT;
		hrtimer_cancel(&timers[type]);
		spin_lock_irqsave(&lock, f);
		pending &= ~BIT(type);
		spin_unlock_irqrestore(&lock, f);
		hrtimer_start(&timers[type], ktime_set(t.tv_sec, t.tv_nsec), HRTIMER_MODE_ABS);
		if (A_BASE(cmd) == A_SET(0))
			return 0;
		fallthrough;
	case A_WAIT:
		return do_wait();
	case A_GET_TIME(0):
		ts = now(type);
		t.tv_sec = ts.tv_sec;
		t.tv_nsec = ts.tv_nsec;
		return copy_to_user((void __user *)arg, &t, sizeof(t)) ? -EFAULT : 0;
	case A_SET_RTC:
		if (copy_from_user(&t, (void __user *)arg, sizeof(t)))
			return -EFAULT;
		ts.tv_sec = t.tv_sec;
		ts.tv_nsec = t.tv_nsec;
		return do_settimeofday64(&ts);
	}
	return -ENOTTY;
}

static const struct file_operations alarm_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = alarm_ioctl,
	.compat_ioctl = alarm_ioctl,
};

static struct miscdevice alarm_misc = {
	.minor = 56,	/* see binder.c: fixed minors 50-56 */
	.name = "alarm",
	.fops = &alarm_fops,
	.mode = 0664,
};

static int __init alarm_lite_init(void)
{
	int i;

	for (i = 0; i < NTYPES; i++)
		hrtimer_setup(&timers[i], fired,
			      i == RTC || i == RTC_WAKEUP ? CLOCK_REALTIME : CLOCK_BOOTTIME,
			      HRTIMER_MODE_ABS);
	return misc_register(&alarm_misc);
}
device_initcall(alarm_lite_init);
