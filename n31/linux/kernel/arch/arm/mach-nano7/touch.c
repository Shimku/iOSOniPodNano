// SPDX-License-Identifier: GPL-2.0-only
/*
 * iPod nano 7G touch screen: the SPI2 multitouch controller, read with the
 * transport the iOS port and nanort use (n31_touch_transport.c, copied in at
 * build time), polled every 10 ms. Reports one contact in screen pixels
 * (0..239, 0..431) as ABS_X / ABS_Y / BTN_TOUCH.
 */
#include <linux/delay.h>
#include <linux/input.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/timekeeping.h>
#include <linux/workqueue.h>
#include "IOS7LeoTouchTransport.h"

struct nano7_touch {
	void __iomem *reg[LEO_TOUCH_REGIONS];
	LeoTouchState st;
	struct input_dev *input;
	struct delayed_work work;
	bool down;
};

static uint32_t t_read(void *c, uint32_t r, uint32_t o)
{
	struct nano7_touch *t = c;

	return readl(t->reg[r & 3] + o);
}

static void t_write(void *c, uint32_t r, uint32_t o, uint32_t v)
{
	struct nano7_touch *t = c;

	writel(v, t->reg[r & 3] + o);
}

static uint64_t t_now(void *c)
{
	return ktime_get_ns();
}

static int t_delay(void *c, uint32_t us)
{
	udelay(us);
	return 0;
}

static void nano7_touch_poll(struct work_struct *w)
{
	struct nano7_touch *t = container_of(to_delayed_work(w), struct nano7_touch, work);
	LeoTouchReport r;
	int n;

	for (n = 0; n < 4 && leo_touch_transport_poll(&t->st, &r) == 1; n++) {
		if (r.down) {
			input_report_abs(t->input, ABS_X, r.x);
			input_report_abs(t->input, ABS_Y, r.y);
		}
		if (r.down != t->down)
			input_report_key(t->input, BTN_TOUCH, r.down);
		input_sync(t->input);
		t->down = r.down;
	}
	schedule_delayed_work(&t->work, msecs_to_jiffies(10));
}

static int nano7_touch_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct nano7_touch *t;
	LeoTouchIO io = { 0 };
	struct resource *res;
	int i, ret;

	t = devm_kzalloc(dev, sizeof(*t), GFP_KERNEL);
	if (!t)
		return -ENOMEM;
	for (i = 0; i < LEO_TOUCH_REGIONS; i++) {
		res = platform_get_resource(pdev, IORESOURCE_MEM, i);
		if (!res)
			return -EINVAL;
		t->reg[i] = devm_ioremap(dev, res->start, resource_size(res));
		if (!t->reg[i])
			return -ENOMEM;
	}
	io.cookie = t;
	io.read = t_read;
	io.write = t_write;
	io.now_ns = t_now;
	io.delay_us = t_delay;
	ret = leo_touch_transport_init(&t->st, &io);
	if (ret) {
		dev_warn(dev, "touch controller did not start (%d)\n", ret);
		return -ENODEV;
	}

	t->input = devm_input_allocate_device(dev);
	if (!t->input)
		return -ENOMEM;
	t->input->name = "iPod nano touch screen";
	t->input->phys = "nano7/spi2";
	input_set_capability(t->input, EV_KEY, BTN_TOUCH);
	input_set_abs_params(t->input, ABS_X, 0, 239, 0, 0);
	input_set_abs_params(t->input, ABS_Y, 0, 431, 0, 0);
	__set_bit(INPUT_PROP_DIRECT, t->input->propbit);
	ret = input_register_device(t->input);
	if (ret)
		return ret;
	INIT_DELAYED_WORK(&t->work, nano7_touch_poll);
	schedule_delayed_work(&t->work, msecs_to_jiffies(10));
	dev_info(dev, "touch screen ready\n");
	return 0;
}

static const struct of_device_id nano7_touch_of[] = {
	{ .compatible = "apple,s5l8740-touch" },
	{ }
};

static struct platform_driver nano7_touch_driver = {
	.probe = nano7_touch_probe,
	.driver = { .name = "nano7-touch", .of_match_table = nano7_touch_of },
};
builtin_platform_driver(nano7_touch_driver);
