// SPDX-License-Identifier: GPL-2.0-only
/*
 * iPod nano 7G buttons, polled every 20 ms (same sequence as nanort's
 * buttons.c, which follows the iOS kernel's N31PMU.cpp):
 *   Home, Power and Play/Pause from the PMU on I2C1 (0x3c900000, slave
 *   0x73, register 7 bit 4 Home, bit 5 Power, register 8 bit 1 Play);
 *   Volume +/- are active-low GPIOs (0x3cf000a4 bits 0 and 1).
 * Reported as KEY_HOME, KEY_POWER, KEY_PLAYPAUSE, KEY_VOLUMEUP/DOWN.
 *
 * Holding Home for 2 seconds restarts the iPod (watchdog), whatever Linux
 * is doing, like nanort's way back to the iPod software.
 *
 * At start it also sets the clock from the PMU's real-time clock, read as
 * the iOS port's N31PMU.cpp syncRTC() does: a 1 Hz counter in registers
 * 0x40-0x43 plus the offset the iPod software keeps in 0x74-0x77 (both
 * little-endian) is Unix time, UTC. Only read, never written.
 */
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/reboot.h>
#include <linux/timekeeping.h>
#include <linux/workqueue.h>

#include "nano7-pmu.h"

#define PMU_ADDR	0x73
#define BYTE_DONE	0x100
#define STOP_DONE	0x2000
#define HOME_HOLD_MS	2000

struct nano7_btn {
	void __iomem *i2c, *clk, *gpio;
	struct input_dev *input;
	struct delayed_work work;
	u8 r7_idle, r8_idle;
	u32 pmu, pending, pending_cnt, reported, stops_lost, garbled, garbled_run;
	ktime_t home_since;	/* when Home went down (clocksource time), 0 if up */
};

/* one user of I2C1 at a time: the poll below and nano7_pmu_set_verify() */
static DEFINE_MUTEX(pmu_mutex);
static struct nano7_btn *pmu_btn;

static u32 r32(struct nano7_btn *b, u32 off)
{
	u32 v;

	dsb(sy);
	v = readl(b->i2c + off);
	dsb(sy);
	return v;
}

static void w32(struct nano7_btn *b, u32 off, u32 v)
{
	writel(v, b->i2c + off);
	dsb(sy);
}

static void i2c1_init(struct nano7_btn *b)
{
	writel(readl(b->clk + 0x4c) & ~0x40u, b->clk + 0x4c);
	writel(readl(b->clk + 0x6c) & ~0x1000u, b->clk + 0x6c);
	w32(b, 0x08, 0x40); w32(b, 0x14, 1); w32(b, 0x18, 0); w32(b, 0x04, 0x80);
	w32(b, 0x00, 0); w32(b, 0x04, 0); w32(b, 0x0c, 0x40); w32(b, 0x00, 0x181);
	w32(b, 0x04, 0x10); w32(b, 0x28, 0);
	w32(b, 0x20, BYTE_DONE | STOP_DONE);
}

static bool byte_done(struct nano7_btn *b)
{
	ktime_t t0 = ktime_get();
	int i;

	for (i = 0; i < 65536; i++) {
		if ((r32(b, 0x20) & BYTE_DONE) || !(r32(b, 0x04) & 0x20))
			return true;
		if (ktime_us_delta(ktime_get(), t0) >= 5000)
			break;
	}
	return false;
}

static void resume_ack(struct nano7_btn *b, u32 ack)
{
	w32(b, 0x00, (r32(b, 0x00) & ~0x90u) | ack);
	w32(b, 0x20, BYTE_DONE);
	w32(b, 0x00, r32(b, 0x00));
}

static void i2c_stop(struct nano7_btn *b, u32 mode)
{
	u32 tries = b->stops_lost >= 4 ? 1 : 10;
	bool done = false;
	ktime_t t0;
	int i;

	w32(b, 0x20, STOP_DONE);
	w32(b, 0x00, r32(b, 0x00) | 0x2000);
	while (tries-- && !done) {
		w32(b, 0x04, mode);
		resume_ack(b, 0x80);
		t0 = ktime_get();
		for (i = 0; i < 8192; i++) {
			if ((r32(b, 0x20) & STOP_DONE) || !(r32(b, 0x04) & 0x20)) {
				done = true;
				break;
			}
			if (ktime_us_delta(ktime_get(), t0) >= 1000)
				break;
		}
	}
	if (!done) {
		b->stops_lost++;
		i2c1_init(b);
		return;
	}
	b->stops_lost = 0;
	w32(b, 0x00, r32(b, 0x00) & ~0x2010u);
	w32(b, 0x20, BYTE_DONE | STOP_DONE);
	w32(b, 0x00, r32(b, 0x00));
}

static bool i2c_start(struct nano7_btn *b, u32 mode, u8 addr8)
{
	ktime_t t0;

	udelay(30);
	t0 = ktime_get();
	while ((r32(b, 0x04) & 0x20) && ktime_us_delta(ktime_get(), t0) < 1000)
		;
	w32(b, 0x20, BYTE_DONE | STOP_DONE);
	w32(b, 0x00, 0x181);
	w32(b, 0x04, mode);
	w32(b, 0x0c, addr8);
	w32(b, 0x04, mode | 0x20);
	if (!byte_done(b))
		return false;
	return (r32(b, 0x04) & 1) == 0;
}

static bool pmu_read(struct nano7_btn *b, u8 reg, u8 *out, u32 len)
{
	int attempt;
	u32 i;

	for (attempt = 0; attempt < 2; attempt++) {
		bool ok = true;

		if (!i2c_start(b, 0xd0, PMU_ADDR << 1)) {
			i2c_stop(b, 0xd0);
			continue;
		}
		w32(b, 0x0c, reg);
		resume_ack(b, 0x80);
		if (!byte_done(b) || (r32(b, 0x04) & 1)) {
			i2c_stop(b, 0xd0);
			continue;
		}
		i2c_stop(b, 0xd0);
		if (!i2c_start(b, 0x90, (PMU_ADDR << 1) | 1)) {
			i2c_stop(b, 0x90);
			continue;
		}
		for (i = 0; i < len; i++) {
			resume_ack(b, i + 1 < len ? 0x80 : 0x00);
			if (!byte_done(b)) {
				ok = false;
				break;
			}
			out[i] = r32(b, 0x0c) & 0xff;
		}
		i2c_stop(b, 0x90);
		if (ok)
			return true;
	}
	return false;
}

static bool pmu_write(struct nano7_btn *b, u8 reg, u8 val)
{
	bool ok;

	if (!i2c_start(b, 0xd0, PMU_ADDR << 1)) {
		i2c_stop(b, 0xd0);
		return false;
	}
	w32(b, 0x0c, reg);
	resume_ack(b, 0x80);
	if (!byte_done(b) || (r32(b, 0x04) & 1)) {
		i2c_stop(b, 0xd0);
		return false;
	}
	w32(b, 0x0c, val);
	resume_ack(b, 0x80);
	ok = byte_done(b) && !(r32(b, 0x04) & 1);
	i2c_stop(b, 0xd0);
	return ok;
}

static const struct { u32 bit; unsigned int code; } keymap[] = {
	{ BIT(0), KEY_HOME }, { BIT(1), KEY_POWER }, { BIT(2), KEY_PLAYPAUSE },
	{ BIT(3), KEY_VOLUMEUP }, { BIT(4), KEY_VOLUMEDOWN },
};

/*
 * The poll has its own work queue: high priority, and with a thread of its
 * own kept for when memory is short (WQ_MEM_RECLAIM). On the kernel's
 * shared queue it waits behind other work, and a new worker for it needs
 * memory; on an iPod short of memory (Android 1.6 at a black screen, 2 Dec)
 * holding Home did nothing. Hold Home is the way out, so it must still run.
 */
static struct workqueue_struct *btn_wq;

static void nano7_btn_poll(struct work_struct *w)
{
	struct nano7_btn *b = container_of(to_delayed_work(w), struct nano7_btn, work);
	u32 cur = 0, v, changed;
	u8 r[2], ev3;
	bool ok;
	int i;

	v = readl(b->gpio + 0xa4);
	if (!(v & 1))
		cur |= BIT(3);
	if (!(v & 2))
		cur |= BIT(4);
	mutex_lock(&pmu_mutex);
	ok = pmu_read(b, 7, r, 2);
	/* Reg 7 bit 3 (0x08) is set while Home is down on Nikita's iPod: his
	 * dmesg (1 Dec) shows "ignored a garbled PMU read 2a 0e" once per
	 * Home press with idle 32 0e, i.e. bit 4 (Home) and bit 3 changed
	 * together. Counting that as garbled dropped every short Home press
	 * (only a press over 0.5 s got through, after the idle bits were
	 * relearned), which is why apps never saw Home. Bit 3 is not a
	 * button: it is allowed to change and is otherwise ignored. */
	if (ok && ((r[0] ^ b->r7_idle) & ~0x38u || (r[1] ^ b->r8_idle) & ~0x02u)) {
		/* Only the button bits (reg 7 0x30, reg 8 0x02) should ever
		 * change. A sample with any other bit off its idle value is
		 * most likely a garbled transfer: the I2C waits above are
		 * wall-clock timeouts, and under heavy load (the 110M model
		 * streamed from flash) they can expire mid-transfer, leaving
		 * the bytes shifted (reg 8's 0x02 in reg 7's place reads as
		 * Home and Power both pressed). In NanoEmu Chat once closed
		 * itself during a long 110M answer this way: a PMU read past
		 * reg 8 and a button acknowledge with no button touched.
		 * Drop such samples and restart the debounce. If one persists
		 * for half a second it is real (a status bit we do not know
		 * changed): take it as the new idle value, buttons keep working. */
		ok = false;
		b->pending_cnt = 0;
		b->garbled++;
		if (++b->garbled_run >= 25) {
			b->r7_idle = (b->r7_idle & 0x38u) | (r[0] & ~0x38u);
			b->r8_idle = (b->r8_idle & 0x02u) | (r[1] & ~0x02u);
			b->garbled_run = 0;
			pr_info("nano7-buttons: PMU idle bits now %02x %02x\n", b->r7_idle, b->r8_idle);
		} else {
			pr_info_ratelimited("nano7-buttons: ignored a garbled PMU read %02x %02x (%u so far)\n",
					    r[0], r[1], b->garbled);
		}
	} else if (ok) {
		b->garbled_run = 0;
	}
	if (ok) {
		u32 next = 0;

		if ((r[0] ^ b->r7_idle) & 0x10)
			next |= BIT(0);
		if ((r[0] ^ b->r7_idle) & 0x20)
			next |= BIT(1);
		if ((r[1] ^ b->r8_idle) & 0x02)
			next |= BIT(2);
		if (next == b->pending)
			b->pending_cnt++;
		else {
			b->pending = next;
			b->pending_cnt = 1;
		}
		if (b->pending_cnt >= 2 && next != b->pmu) {
			/* acknowledge the PMU's button events, as iOS does */
			if (pmu_read(b, 3, &ev3, 1) && ev3)
				pmu_write(b, 3, ev3);
			b->pmu = next;
			/* one line a change, for "dmesg | grep buttons" on the iPod */
			pr_info("nano7-buttons: PMU %02x %02x (idle %02x %02x): Home %u Power %u Play %u\n",
				r[0], r[1], b->r7_idle, b->r8_idle, !!(next & BIT(0)),
				!!(next & BIT(1)), !!(next & BIT(2)));
		}
	}
	mutex_unlock(&pmu_mutex);
	cur |= b->pmu;

	changed = cur ^ b->reported;
	for (i = 0; i < ARRAY_SIZE(keymap); i++)
		if (changed & keymap[i].bit)
			input_report_key(b->input, keymap[i].code, !!(cur & keymap[i].bit));
	if (changed)
		input_sync(b->input);
	b->reported = cur;

	if (cur & BIT(0)) {
		/* Timed with the clocksource, not jiffies: with the periodic
		 * 100 Hz tick a busy system (Android 4.0 swapping in NanoEmu,
		 * 1 Dec) loses ticks, and a 2.6 s hold counted as under 2 s. */
		ktime_t now = ktime_get();

		if (!b->home_since)
			b->home_since = now ? now : 1;
		else if (ktime_ms_delta(now, b->home_since) >= HOME_HOLD_MS) {
			pr_emerg("nano7: Home held for 2 seconds, restarting the iPod\n");
			emergency_restart();
		}
	} else {
		b->home_since = 0;
	}
	queue_delayed_work(btn_wq, &b->work, msecs_to_jiffies(20));
}

bool nano7_pmu_set_verify(u8 reg, u8 val)
{
	bool ok = false;
	u8 rd;
	int i;

	for (i = 0; i < 8 && !ok; i++) {
		if (i)
			msleep(2);
		mutex_lock(&pmu_mutex);
		if (pmu_btn && pmu_write(pmu_btn, reg, val) && pmu_read(pmu_btn, reg, &rd, 1))
			ok = rd == val;
		mutex_unlock(&pmu_mutex);
	}
	return ok;
}
EXPORT_SYMBOL_GPL(nano7_pmu_set_verify);

/* the clock from the PMU (see the top). Reading 0x40 latches the counter's
 * four bytes (NanoEmu's model of the PMU, from the iPod software). Below
 * 2017 the PMU clock was never set: the clock is left as it is. */
static void nano7_btn_set_clock(struct nano7_btn *b, struct device *dev)
{
	static const u8 regs[8] = { 0x40, 0x41, 0x42, 0x43, 0x74, 0x75, 0x76, 0x77 };
	struct timespec64 ts = { 0 };
	u8 v[8];
	u32 cnt, off;
	int i;

	for (i = 0; i < 8; i++)
		if (!pmu_read(b, regs[i], &v[i], 1)) {
			dev_info(dev, "clock: PMU register %02x unreadable, clock not set\n", regs[i]);
			return;
		}
	cnt = v[0] | v[1] << 8 | v[2] << 16 | (u32)v[3] << 24;
	off = v[4] | v[5] << 8 | v[6] << 16 | (u32)v[7] << 24;
	ts.tv_sec = (u32)(cnt + off);
	if (ts.tv_sec < 1500000000) {
		dev_info(dev, "clock: PMU says %lld (counter %u + offset %u), never set: clock not set\n",
			 (long long)ts.tv_sec, cnt, off);
		return;
	}
	if (do_settimeofday64(&ts))
		return;
	dev_info(dev, "clock: %ptTs UTC from the PMU\n", &ts.tv_sec);
}

static int nano7_btn_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct nano7_btn *b;
	u8 r[2], prev[2] = { 0xff, 0xff };
	bool good = false;
	struct resource *res;
	int i, ret;

	b = devm_kzalloc(dev, sizeof(*b), GFP_KERNEL);
	if (!b)
		return -ENOMEM;
	for (i = 0; i < 3; i++) {
		void __iomem *p;

		res = platform_get_resource(pdev, IORESOURCE_MEM, i);
		if (!res)
			return -EINVAL;
		/* CLKCON and GPIO are shared with other users: map, don't claim */
		p = devm_ioremap(dev, res->start, resource_size(res));
		if (!p)
			return -ENOMEM;
		if (i == 0)
			b->i2c = p;
		else if (i == 1)
			b->clk = p;
		else
			b->gpio = p;
	}

	i2c1_init(b);
	b->r7_idle = 0x30;
	b->r8_idle = 0x02;
	for (i = 0; i < 6 && !good; i++) {
		if (!pmu_read(b, 7, r, 2))
			continue;
		if (r[0] == prev[0] && r[1] == prev[1] && (r[0] & 0x30) == 0x30 && (r[1] & 0x02) == 0x02)
			good = true;
		prev[0] = r[0];
		prev[1] = r[1];
		mdelay(2);
	}
	if (good) {
		b->r7_idle = r[0];
		b->r8_idle = r[1];
	}
	nano7_btn_set_clock(b, dev);

	b->input = devm_input_allocate_device(dev);
	if (!b->input)
		return -ENOMEM;
	b->input->name = "iPod nano buttons";
	b->input->phys = "nano7/pmu";
	for (i = 0; i < ARRAY_SIZE(keymap); i++)
		input_set_capability(b->input, EV_KEY, keymap[i].code);
	ret = input_register_device(b->input);
	if (ret)
		return ret;
	mutex_lock(&pmu_mutex);
	pmu_btn = b;
	mutex_unlock(&pmu_mutex);
	btn_wq = alloc_workqueue("nano7-buttons", WQ_HIGHPRI | WQ_MEM_RECLAIM, 1);
	if (!btn_wq)
		return -ENOMEM;
	INIT_DELAYED_WORK(&b->work, nano7_btn_poll);
	queue_delayed_work(btn_wq, &b->work, msecs_to_jiffies(20));
	dev_info(dev, "buttons ready (idle r7=%02x r8=%02x%s); hold Home 2 s to restart\n",
		 b->r7_idle, b->r8_idle, good ? "" : ", defaults");
	return 0;
}

static const struct of_device_id nano7_btn_of[] = {
	{ .compatible = "apple,s5l8740-buttons" },
	{ }
};

static struct platform_driver nano7_btn_driver = {
	.probe = nano7_btn_probe,
	.driver = { .name = "nano7-buttons", .of_match_table = nano7_btn_of },
};
builtin_platform_driver(nano7_btn_driver);
