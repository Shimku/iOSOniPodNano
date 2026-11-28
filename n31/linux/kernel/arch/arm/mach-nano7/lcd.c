// SPDX-License-Identifier: GPL-2.0-only
/*
 * iPod nano 7G panel refresh for a framebuffer at a fixed address.
 *
 * The panel is a MIPI DSI command-mode panel with its own frame memory: it
 * only shows a new picture when the LCD controller sends one with a DCS
 * "memory write". simple-framebuffer gives Linux the framebuffer; this
 * driver points LCD window 0 at it (32-bit, 240 x 432) and sends it to the
 * panel 20 times a second, with the same register sequence as nanort's
 * present (taken from the iOS kernel's pe_s5l8740_n31.c):
 *   LCD 0x38900000: window 0 at +0x20..+0x34, +0x04 bit 4 enables it;
 *   DSI bridge 0x38300000: +0x80 = 1 starts a frame, 0 ends it, +0x8c
 *   bits 0..1 busy; DSI host 0x3d800000: payload words at +0x38, packet
 *   header at +0x34, FIFO status at +0x44.
 */
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>

#define W		240
#define H		432
#define PERIOD_MS	50

struct nano7_lcd {
	void __iomem *lcd, *bridge, *host;
	u32 fb;
	bool active;
	struct delayed_work work;
};

static void dsi_wait(struct nano7_lcd *p, u32 mask)
{
	u32 v;

	readl_poll_timeout(p->host + 0x44, v, (v & mask) == mask, 50, 20000);
}

static void dsi_long(struct nano7_lcd *p, u32 w0, u32 w1)
{
	writel(readl(p->host + 0x10) & ~BIT(28), p->host + 0x10);
	writel(w0, p->host + 0x38);
	writel(w1, p->host + 0x38);
	writel(0x00000529, p->host + 0x34);	/* DCS long write, 5 bytes */
	dsi_wait(p, 0x500000);
}

static void nano7_lcd_refresh(struct work_struct *w)
{
	struct nano7_lcd *p = container_of(to_delayed_work(w), struct nano7_lcd, work);
	u32 v;

	if (p->active) {
		/* the panel reads a frame in about 18 ms; PERIOD_MS is longer */
		readl_poll_timeout(p->bridge + 0x8c, v, !(v & 3), 100, 30000);
		writel(0, p->bridge + 0x80);
		p->active = false;
	}
	writel(0x002107ff, p->lcd + 0x20);		/* 32-bit, opaque */
	writel(p->fb, p->lcd + 0x24);
	writel(W, p->lcd + 0x28);			/* stride in pixels */
	writel(0, p->lcd + 0x2c);
	writel(W << 16 | H, p->lcd + 0x30);
	writel(0, p->lcd + 0x34);
	writel((readl(p->lcd + 0x04) & ~0x20) | 0x10, p->lcd + 0x04);

	writel(1, p->bridge + 0x80);
	dsi_long(p, 0x0000002a, 0x000000ef);		/* columns 0..239 */
	dsi_long(p, 0x0100002b, 0x000000af);		/* rows 0..431 */
	writel(0x00002c05, p->host + 0x34);		/* memory write start */
	dsi_wait(p, 0x400000);
	p->active = true;
	schedule_delayed_work(&p->work, msecs_to_jiffies(PERIOD_MS));
}

static int nano7_lcd_probe(struct platform_device *pdev)
{
	struct nano7_lcd *p;

	p = devm_kzalloc(&pdev->dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->lcd = devm_platform_ioremap_resource(pdev, 0);
	p->bridge = devm_platform_ioremap_resource(pdev, 1);
	p->host = devm_platform_ioremap_resource(pdev, 2);
	if (IS_ERR(p->lcd) || IS_ERR(p->bridge) || IS_ERR(p->host))
		return -ENXIO;
	if (of_property_read_u32(pdev->dev.of_node, "apple,fb-address", &p->fb))
		return -EINVAL;
	INIT_DELAYED_WORK(&p->work, nano7_lcd_refresh);
	platform_set_drvdata(pdev, p);
	schedule_delayed_work(&p->work, 0);
	dev_info(&pdev->dev, "panel refresh from 0x%08x every %d ms\n", p->fb, PERIOD_MS);
	return 0;
}

static const struct of_device_id nano7_lcd_of[] = {
	{ .compatible = "apple,s5l8740-lcd-refresh" },
	{ }
};

static struct platform_driver nano7_lcd_driver = {
	.probe = nano7_lcd_probe,
	.driver = { .name = "nano7-lcd", .of_match_table = nano7_lcd_of },
};
builtin_platform_driver(nano7_lcd_driver);
