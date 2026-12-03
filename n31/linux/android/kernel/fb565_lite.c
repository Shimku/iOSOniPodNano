// SPDX-License-Identifier: GPL-2.0-only
/*
 * RGB565 fb0 for Android 1.5 to 2.2, whose SurfaceFlinger / gralloc
 * draw 16-bit pixels, in front of the nano's 32-bit (a8r8g8b8)
 * simple-framebuffer. The top byte is alpha and the LCD controller uses
 * it: written as 0 the pixel shows black on the iPod (3 Dec 2026, Chat's
 * screen test; NanoEmu ignored it then), so every pixel gets 0xff. Off until "1" is written to
 * /sys/module/fb565_lite/parameters/enable (Android stage 1 does it for
 * those releases after unbinding simple-framebuffer, so this becomes fb0).
 * The 16-bit buffer is ordinary RAM; a kernel thread converts it to the
 * panel memory 30 times a second (about 0.2 MB read, 0.4 MB written).
 */
#include <linux/delay.h>
#include <linux/sched.h>
#include <linux/fb.h>
#include <linux/io.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>

static struct fb_info *info;
static void __iomem *hw;
static u32 hw_stride;

/* rows the panel's status lines use (mach-nano7/lcd.c), left alone here */
extern int nano7_lcd_band;

/*
 * Only rows that changed since the last copy are converted: the panel
 * memory is uncached, and writing all of it 30 times a second is about
 * 3 million slow stores a second on the iPod (the emulator does not
 * show that cost). A row's sum is cheap: it reads cached RAM.
 */
static u32 row_sum[1024];

static int fb565_thread(void *unused)
{
	int last_band = -1;

	/* above Android's own threads (SurfaceFlinger runs at nice -8): what
	 * Android draws still reaches the panel when something busy runs */
	set_user_nice(current, -10);

	while (!kthread_should_stop()) {
		const u16 *src = (const u16 *)info->screen_buffer;
		u32 x, y, w = info->var.xres, h = info->var.yres;
		int band = READ_ONCE(nano7_lcd_band);
		bool all = band != last_band;	/* first frame, or the status lines came or went */

		last_band = band;
		if (band > 0 && band < h)
			h -= band;
		for (y = 0; y < h && y < ARRAY_SIZE(row_sum); y++) {
			u32 __iomem *d = hw + y * hw_stride;
			const u32 *s32 = (const u32 *)(src + y * w);
			u32 sum = 0x9e3779b9;

			for (x = 0; x < w / 2; x++)
				sum = (sum ^ s32[x]) * 0x01000193 + x;
			if (sum == row_sum[y] && !all)
				continue;
			row_sum[y] = sum;

			for (x = 0; x < w; x++) {
				u32 p = src[y * w + x];
				u32 r = (p >> 11) & 0x1f, g = (p >> 5) & 0x3f, b = p & 0x1f;

				writel_relaxed(0xff000000 | ((r << 3 | r >> 2) << 16) |
					       ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2), d + x);
			}
		}
		schedule_timeout_idle(msecs_to_jiffies(33));
	}
	return 0;
}

static int fb565_mmap(struct fb_info *fi, struct vm_area_struct *vma)
{
	unsigned long len = vma->vm_end - vma->vm_start;

	if (vma->vm_pgoff || len > PAGE_ALIGN(fi->fix.smem_len))
		return -EINVAL;
	return remap_pfn_range(vma, vma->vm_start, fi->fix.smem_start >> PAGE_SHIFT, len,
			       vma->vm_page_prot);
}

static int fb565_setcolreg(unsigned int regno, unsigned int red, unsigned int green,
			   unsigned int blue, unsigned int transp, struct fb_info *fi)
{
	u32 *pal = fi->pseudo_palette;

	if (regno >= 16)
		return -EINVAL;
	pal[regno] = ((red >> 11) << 11) | ((green >> 10) << 5) | (blue >> 11);
	return 0;
}

static const struct fb_ops fb565_ops = {
	.owner = THIS_MODULE,
	__FB_DEFAULT_SYSMEM_OPS_RDWR,
	__FB_DEFAULT_SYSMEM_OPS_DRAW,
	.fb_mmap = fb565_mmap,
	.fb_setcolreg = fb565_setcolreg,
};

static u32 palette[16];

static int fb565_start(void)
{
	struct device_node *np = of_find_compatible_node(NULL, NULL, "simple-framebuffer");
	struct resource res;
	u32 w, h;
	void *buf;
	size_t len;
	int ret;

	if (!np)
		return -ENODEV;
	ret = of_address_to_resource(np, 0, &res);
	if (!ret)
		ret = of_property_read_u32(np, "width", &w);
	if (!ret)
		ret = of_property_read_u32(np, "height", &h);
	if (!ret)
		ret = of_property_read_u32(np, "stride", &hw_stride);
	of_node_put(np);
	if (ret)
		return ret;
	hw = ioremap_wc(res.start, resource_size(&res));
	if (!hw)
		return -ENOMEM;
	len = PAGE_ALIGN(w * h * 2);
	buf = alloc_pages_exact(len, GFP_KERNEL | __GFP_ZERO);
	info = framebuffer_alloc(0, NULL);
	if (!buf || !info) {
		ret = -ENOMEM;
		goto err;
	}
	strscpy(info->fix.id, "nano565", sizeof(info->fix.id));
	info->fix.type = FB_TYPE_PACKED_PIXELS;
	info->fix.visual = FB_VISUAL_TRUECOLOR;
	info->fix.line_length = w * 2;
	info->fix.smem_start = virt_to_phys(buf);
	info->fix.smem_len = len;
	info->var.xres = info->var.xres_virtual = w;
	info->var.yres = info->var.yres_virtual = h;
	info->var.bits_per_pixel = 16;
	info->var.red = (struct fb_bitfield){ 11, 5, 0 };
	info->var.green = (struct fb_bitfield){ 5, 6, 0 };
	info->var.blue = (struct fb_bitfield){ 0, 5, 0 };
	info->var.width = 38;	/* mm, as the panel */
	info->var.height = 69;
	info->var.activate = FB_ACTIVATE_NOW;
	info->var.vmode = FB_VMODE_NONINTERLACED;
	info->screen_buffer = buf;
	info->screen_size = len;
	info->fbops = &fb565_ops;
	info->pseudo_palette = palette;
	info->flags = FBINFO_VIRTFB;
	ret = register_framebuffer(info);
	if (ret)
		goto err;
	kthread_run(fb565_thread, NULL, "fb565");
	fb_info(info, "RGB565 %ux%u in RAM, copied to the panel at %pa\n", w, h, &res.start);
	return 0;
err:
	if (info)
		framebuffer_release(info);
	info = NULL;
	if (buf)
		free_pages_exact(buf, len);
	iounmap(hw);
	return ret;
}

static int fb565_set_enable(const char *val, const struct kernel_param *kp)
{
	bool on;
	int ret = kstrtobool(val, &on);

	if (ret)
		return ret;
	if (!on || info)
		return 0;
	return fb565_start();
}

static const struct kernel_param_ops fb565_enable_ops = { .set = fb565_set_enable };
module_param_cb(enable, &fb565_enable_ops, NULL, 0200);
