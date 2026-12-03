// SPDX-License-Identifier: GPL-2.0-only
/*
 * iPod nano 7G panel refresh for a framebuffer at a fixed address.
 *
 * The panel is a MIPI DSI command-mode panel with its own frame memory: it
 * only shows a new picture when the LCD controller sends one with a DCS
 * "memory write". simple-framebuffer gives Linux the framebuffer; this
 * driver sends it to the panel about 25 to 30 times a second with the sequence
 * the iOS kernel uses on the iPod (xnu/pexpert/arm/pe_s5l8740_n31.c,
 * n31_lcd_present_fmt(); nanort's nr_present() is the same):
 *   1. wait until the DSI bridge is idle (+0x8c bits 0..1, at most 30 ms;
 *      on a timeout release it, +0x80 = 0);
 *   2. LCD 0x38900000: window 0 at +0x20..+0x34 (32-bit, 240 x 432, stride
 *      in pixels), +0x04 bit 4 on, bit 5 off;
 *   3. bridge +0x80 = 1; DSI host 0x3d800000: column and page address
 *      (DCS 0x2a, 0x2b long writes, payload at +0x38, header at +0x34, each
 *      followed by a wait for +0x44 bits 20 and 22, at most 20 ms), then
 *      memory write start (0x2c05, wait for bit 22);
 *   4. keep the bridge on while the panel reads the frame, then +0x80 = 0.
 *      iOS releases it 18 ms later from its 1 kHz timer, or after 20 ms
 *      when it has no timer yet ("proven on real S5L8740 hardware"); this
 *      driver sleeps 20 ms, as in the second case.
 * The framebuffer is mapped write-combined by simplefb, so there are no
 * cache lines to clean; writel() orders the pixel writes before the start.
 */
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/font.h>
#include <linux/kmsg_dump.h>
#include <linux/panic.h>
#include <linux/moduleparam.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>

#define W		240
#define H		432
#define HOLD_US		20000

/* the refresh has its own work queue: high priority (as the hold-Home
 * poll), and a thread kept for when memory is short (WQ_MEM_RECLAIM), so
 * the panel keeps showing what is drawn, and the status lines, while
 * memory is low or something busy runs above the normal priority. On an
 * iPod (3 Dec) Android's screen went black with no status lines while
 * hold Home still worked: the Home poll had high priority, this did not. */
static struct workqueue_struct *lcd_wq;

struct nano7_lcd {
	void __iomem *lcd, *bridge, *host, *fbv;
	u32 fb;
	struct delayed_work work;
};

/*
 * Status lines at the bottom of the panel (Android start diagnostics).
 * Android's stage 1 writes up to 5 lines, separated by '|', to
 * /sys/module/nano7_lcd/parameters/status; an empty string hides them.
 * They are drawn into the framebuffer just before each frame is sent, so
 * they stay on top of whatever Linux or Android draws. nano7_lcd_band is
 * the height in pixels they take (fb565_lite leaves those rows alone).
 * Pixels are a8r8g8b8 and the LCD controller uses the alpha byte (0 shows
 * black on the iPod, 3 Dec 2026), so they are written opaque.
 */
#undef MODULE_PARAM_PREFIX
#define MODULE_PARAM_PREFIX "nano7_lcd."
#define ST_LINES	5
#define ST_COLS		40
static DEFINE_SPINLOCK(st_lock);
static char st_text[ST_LINES][ST_COLS + 1];
static int st_n;
int nano7_lcd_band;
EXPORT_SYMBOL_GPL(nano7_lcd_band);

static int st_set(const char *val, const struct kernel_param *kp)
{
	char tmp[ST_LINES][ST_COLS + 1] = { };
	int n = 0, c = 0;
	unsigned long f;

	for (; *val && n < ST_LINES; val++) {
		if (*val == '|' || *val == '\n') {
			n++;
			c = 0;
			continue;
		}
		if (c < ST_COLS)
			tmp[n][c++] = (*val >= 32 && *val < 127) ? *val : '?';
	}
	if (n < ST_LINES && c)
		n++;
	while (n && !tmp[n - 1][0])
		n--;
	spin_lock_irqsave(&st_lock, f);
	memcpy(st_text, tmp, sizeof(tmp));
	st_n = n;
	spin_unlock_irqrestore(&st_lock, f);
	return 0;
}

static int st_get(char *buf, const struct kernel_param *kp)
{
	int i, len = 0;

	for (i = 0; i < st_n; i++)
		len += scnprintf(buf + len, PAGE_SIZE - len, "%s%s", i ? "|" : "", st_text[i]);
	return len + scnprintf(buf + len, PAGE_SIZE - len, "\n");
}

static const struct kernel_param_ops st_ops = { .set = st_set, .get = st_get };
module_param_cb(status, &st_ops, NULL, 0644);
MODULE_PARM_DESC(status, "up to 5 status lines at the bottom of the panel, '|' between lines");

static void st_draw(struct nano7_lcd *p)
{
	static const struct font_desc *font;
	char t[ST_LINES][ST_COLS + 1];
	int n, i, x, r, lh;
	unsigned long f;

	if (!p->fbv)
		return;
	if (!font)
		font = find_font("ProFont6x11");
	if (!font)
		return;
	spin_lock_irqsave(&st_lock, f);
	memcpy(t, st_text, sizeof(t));
	n = st_n;
	spin_unlock_irqrestore(&st_lock, f);
	lh = font->height + 1;
	nano7_lcd_band = n * lh;
	if (!n)
		return;
	for (i = 0; i < n; i++) {
		int y0 = H - (n - i) * lh;

		for (r = 0; r < lh; r++) {
			u32 __iomem *row = p->fbv + (y0 + r) * W * 4;
			const u8 *g;

			for (x = 0; x < W; x++) {
				int col = x / font->width, cx = x % font->width;
				u8 ch = col < ST_COLS ? (u8)t[i][col] : 0;
				u32 px = 0xff101010;

				if (r < font->height && ch > 32) {
					g = (const u8 *)font->data + ch * font->height;
					if (g[r] & (0x80 >> cx))
						px = i ? 0xffffffff : 0xffffd040;
				}
				writel_relaxed(px, row + x);
			}
		}
	}
}

static bool lcd_in_panic;	/* no sleeping: the frame is sent from panic() */

static void dsi_wait(struct nano7_lcd *p, u32 mask)
{
	u32 v;

	if (lcd_in_panic)
		readl_poll_timeout_atomic(p->host + 0x44, v, (v & mask) == mask, 10, 20000);
	else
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

/* one frame to the panel (from the refresh work, or from panic(): then no sleeping) */
static void lcd_frame(struct nano7_lcd *p)
{
	u32 v;
	int busy = lcd_in_panic ? readl_poll_timeout_atomic(p->bridge + 0x8c, v, !(v & 3), 10, 30000)
				: readl_poll_timeout(p->bridge + 0x8c, v, !(v & 3), 100, 30000);

	if (busy)
		writel(0, p->bridge + 0x80);

	st_draw(p);
	wmb();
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
	if (lcd_in_panic)
		mdelay(HOLD_US / 1000);
	else
		usleep_range(HOLD_US, HOLD_US + 1000);	/* the panel reads the frame */
	writel(0, p->bridge + 0x80);
}

static void nano7_lcd_refresh(struct work_struct *w)
{
	struct nano7_lcd *p = container_of(to_delayed_work(w), struct nano7_lcd, work);

	lcd_frame(p);
	queue_delayed_work(lcd_wq, &p->work, 1);	/* next tick: a frame every 30-40 ms */
}

/*
 * When the kernel panics (a soft lockup restarts the iPod this way, see
 * android/kernel/android.config), the USB log cannot carry it any more (its
 * sender is a program, and programs no longer run) and the screen stops
 * being refreshed. So the panic's own words go on the screen, as the status
 * lines, in one frame sent from here: what stopped, the lockup or fault
 * line, and the PC and LR lines (where the CPU was). panic=10 then restarts
 * the iPod 10 s later: time for a photo. The kernel's last lines (and the
 * text console, where it is on) would draw over them, so they are drawn
 * and sent again from panic_blink, about every 200 ms while it waits.
 */
static struct nano7_lcd *lcd_panic_p;

static long lcd_panic_blink(int state)
{
	if (lcd_panic_p)
		lcd_frame(lcd_panic_p);
	return HOLD_US / 1000 + 5;	/* about the time the frame took, in ms */
}

static void st_pick(char *dst, const char *line, size_t len)
{
	size_t i = 0;

	if (len && line[0] == '[') {	/* the time stamp */
		const char *e = memchr(line, ']', len);

		if (e) {
			len -= e + 1 - line;
			line = e + 1;
			while (len && *line == ' ') {
				line++;
				len--;
			}
		}
	}
	for (; i < ST_COLS && i < len && line[i] != '\n'; i++)
		dst[i] = (line[i] >= 32 && line[i] < 127) ? line[i] : '?';
	dst[i] = 0;
}

static void lcd_panic_dump(struct kmsg_dumper *d, struct kmsg_dump_detail *detail)
{
	static char line[160];
	char t[ST_LINES][ST_COLS + 1] = { };
	struct nano7_lcd *p = lcd_panic_p;
	struct kmsg_dump_iter it;
	size_t len;
	int k;

	if (!p || detail->reason != KMSG_DUMP_PANIC)
		return;
	snprintf(t[0], sizeof(t[0]), "STOPPED: %s", detail->description ? detail->description : "panic");
	kmsg_dump_rewind(&it);
	while (kmsg_dump_get_line(&it, false, line, sizeof(line) - 1, &len)) {
		line[len] = 0;
		if (strstr(line, "soft lockup") || strstr(line, "Unable to handle") ||
		    strstr(line, "Internal error") || strstr(line, "BUG:"))
			st_pick(t[1], line, len);
		else if (strstr(line, "PC is at "))
			st_pick(t[2], line, len);
		else if (strstr(line, "LR is at "))
			st_pick(t[3], line, len);
	}
	/* st_text without the lock: panic() runs alone on this one CPU */
	memcpy(st_text, t, sizeof(t));
	st_n = ST_LINES;
	lcd_in_panic = true;
	for (k = 0; k < 2; k++)		/* twice, in case a frame was half sent */
		lcd_frame(p);
	if (!panic_blink)
		panic_blink = lcd_panic_blink;
}

static struct kmsg_dumper lcd_dumper = {
	.dump = lcd_panic_dump,
	.max_reason = KMSG_DUMP_PANIC,
};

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
	p->fbv = ioremap_wc(p->fb, W * H * 4);	/* status lines only */
	lcd_wq = alloc_workqueue("nano7-lcd", WQ_HIGHPRI | WQ_MEM_RECLAIM, 1);
	if (!lcd_wq)
		return -ENOMEM;
	INIT_DELAYED_WORK(&p->work, nano7_lcd_refresh);
	platform_set_drvdata(pdev, p);
	queue_delayed_work(lcd_wq, &p->work, 0);
	lcd_panic_p = p;
	kmsg_dump_register(&lcd_dumper);
	dev_info(&pdev->dev, "panel refresh from 0x%08x\n", p->fb);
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
