// SPDX-License-Identifier: GPL-2.0-only
/*
 * CPU clock of the iPod nano 7G (S5L8740) for cpufreq.
 *
 * What is known, and from where (nothing here is guessed beyond it):
 *  - CLKCON (0x3c500000) +0x00 is the CPU clock: bits 13:12 pick the source
 *    (1 = PLL1, 2 = PLL2), bits 3:0 are the divider - 1. On an iPod running
 *    iOS it reads 0x40009001: PLL1 / 2 = 342 MHz (NanoEmu's
 *    docs/research/oc.md, from a device snapshot; NanoEmu's nano7_power.c
 *    decodes the same bits; NanoApps' Probe app measured about 324 MHz on a
 *    real nano). PLL1 is 684 MHz and PLL2 266 MHz in that snapshot
 *    (PLL1_CON +0x20 = 0x03000558, PLL2_CON +0x24 = 0x03000429, 24 MHz
 *    reference, F = 24 * M / (P * 2^S)).
 *  - iOS itself changes this register: its own frequency scaling uses
 *    PLL1 / 2 = 342 MHz when busy and PLL2 / 2 = 133 MHz when idle (source
 *    and divider bits 0x1001 and 0x2001; oc.md and nano7_power.c).
 *  - 684 MHz (PLL1 / 1): the iOS port (xnu/pexpert/arm/pe_s5l8740_n31.c,
 *    n31_boost_cpu_clock()) switches to it at every start on real iPods,
 *    with the bus dividers changed first; see ios_boost below. The plain
 *    table entry (max684) changes only the CPU divider and so also doubles
 *    the bus clocks: keep it off.
 *  - iOS makes the switch from code in IRAM, and its exact sequence (and
 *    whether it touches other dividers at the same time) is not known.
 *
 * So this driver is careful:
 *  - cpuinfo_cur_freq is always the current clock, read from the
 *    register. scaling_cur_freq is cpufreq's own record: ios_boost below
 *    changes the register directly, so until cpuinfo_cur_freq is read once
 *    (which brings the record up to date), scaling_cur_freq still shows
 *    the old clock.
 *  - It changes the clock only after "echo 1 >
 *    /sys/module/nano7_cpufreq/parameters/enable"; until then every change
 *    is refused. The default governor is "userspace", which changes
 *    nothing by itself, so the clock stays where iOS left it.
 *  - The table is 133 and 342 MHz (both used by iOS). 684 MHz is added only
 *    with nano7_cpufreq.max684=1 on the kernel command line.
 *  - A change rewrites only the source and divider bits, as iOS's values
 *    do, and keeps every other bit.
 */
#include <linux/cpufreq.h>
#include <linux/delay.h>
#include <linux/irqflags.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#define CPU_CLK		0x00
#define PLL1_CON	0x20
#define PLL2_CON	0x24
#define SRC_SHIFT	12
#define SRC_MASK	(3u << SRC_SHIFT)
#define DIV_MASK	0xfu
#define SRC_PLL1	1u
#define SRC_PLL2	2u

static bool enable;
module_param(enable, bool, 0644);
MODULE_PARM_DESC(enable, "allow clock changes (default off)");
static bool max684;
module_param(max684, bool, 0444);
MODULE_PARM_DESC(max684, "offer 684 MHz, which iOS does not use (default off)");

static void __iomem *clk;
static unsigned int pll_khz[4] = { 24000, 684000, 266000, 486000 };

/* source and divider bits of each entry in .driver_data */
#define SEL(src, div)	(((src) << SRC_SHIFT) | ((div) - 1u))
static struct cpufreq_frequency_table table[] = {
	{ .frequency = 133000, .driver_data = SEL(SRC_PLL2, 2) },
	{ .frequency = 342000, .driver_data = SEL(SRC_PLL1, 2) },
	{ .frequency = 684000, .driver_data = SEL(SRC_PLL1, 1) },
	{ .frequency = CPUFREQ_TABLE_END },
};

static unsigned int pll_from_reg(u32 v)
{
	u32 p = (v >> 23) & 0x3f, m = (v >> 3) & 0x3ff, s = v & 7;

	return p ? 24000u * m / (p << s) : 0;	/* 24000 * 1023 fits in 32 bits */
}

static unsigned int nano7_get(unsigned int cpu)
{
	u32 v = readl(clk + CPU_CLK);

	return pll_khz[(v & SRC_MASK) >> SRC_SHIFT] / ((v & DIV_MASK) + 1u);
}

static int nano7_target(struct cpufreq_policy *policy, unsigned int i)
{
	u32 v;

	if (!enable) {
		pr_info_ratelimited("nano7-cpufreq: changes are off (parameters/enable)\n");
		return -EPERM;
	}
	v = readl(clk + CPU_CLK);
	v = (v & ~(SRC_MASK | DIV_MASK)) | table[i].driver_data;
	writel(v, clk + CPU_CLK);
	dsb(sy);
	isb();
	return 0;
}

/*
 * The iOS port's own switch to 684 MHz (xnu/pexpert/arm/pe_s5l8740_n31.c,
 * n31_boost_cpu_clock(), nfzerox; it runs at every iOS start on real iPods,
 * which is why iOS there runs at twice Linux's speed): only from the exact
 * stock state (CPU PLL1 / 2 = 342 MHz, bus dividers 0x00404240, PLL1
 * 0x03000558 locked and on, no other divider fed from PLL1 at +0x08..+0x18
 * and no +0x08..+0x1c source field 1), first the bus dividers /2,/2,/4 ->
 * /4,/4,/8 (0x00424642) so the buses keep their rates, then the CPU
 * divider /2 -> /1. Each write is read back within 200 us, as there; on a
 * failure the old values go back. Unlike the iOS port, +0x1c (NAND and DRAM
 * clocks) and ACTLR are left alone. Android's stage 1 asks for it
 * (echo 1 > /sys/module/nano7_cpufreq/parameters/ios_boost).
 */
#define CLK_DIV		0x04
#define CLK_LOCK	0x40
#define CLK_EN		0x44
static bool clk_wr(u32 off, u32 val)
{
	int i;

	writel(val, clk + off);
	dsb(sy);
	for (i = 0; i < 200; i++) {
		if (readl(clk + off) == val)
			return true;
		udelay(1);
	}
	return false;
}

static int boost_set(const char *val, const struct kernel_param *kp)
{
	u32 sys, div, pll, en, lck, o, v;
	bool on;
	int ret = kstrtobool(val, &on);
	unsigned long f;

	if (ret)
		return ret;
	if (!on || !clk)
		return 0;
	sys = readl(clk + CPU_CLK);
	div = readl(clk + CLK_DIV);
	pll = readl(clk + PLL1_CON);
	en = readl(clk + CLK_EN);
	lck = readl(clk + CLK_LOCK);
	if ((sys & 0x300fu) == 0x1000u) {
		pr_info("nano7-cpufreq: already at 684 MHz\n");
		return 0;
	}
	if ((sys & 0x300fu) != 0x1001u || div != 0x00404240u || pll != 0x03000558u ||
	    (en & 0x30003u) != 0x30003u || (lck & 3u) != 3u) {
		pr_info("nano7-cpufreq: 684 MHz skipped, not the stock state (%08x %08x %08x %08x %08x)\n",
			sys, div, pll, en, lck);
		return 0;
	}
	for (o = 0x08; o <= 0x1c; o += 4) {
		v = readl(clk + o);
		if ((((v >> 28) & 3u) == 1u && o != 0x1c) || (((v >> 12) & 3u) == 1u)) {
			pr_info("nano7-cpufreq: 684 MHz skipped, +%02x is fed from PLL1 (%08x)\n", o, v);
			return 0;
		}
	}
	local_irq_save(f);
	if (clk_wr(CLK_DIV, 0x00424642u) && clk_wr(CPU_CLK, sys & ~DIV_MASK)) {
		local_irq_restore(f);
		pr_info("nano7-cpufreq: CPU 342 -> 684 MHz (the iOS port's switch), buses unchanged\n");
		return 0;
	}
	clk_wr(CPU_CLK, sys);
	clk_wr(CLK_DIV, div);
	local_irq_restore(f);
	pr_info("nano7-cpufreq: 684 MHz switch did not read back; back to 342 MHz\n");
	return 0;
}

static const struct kernel_param_ops boost_ops = { .set = boost_set };
module_param_cb(ios_boost, &boost_ops, NULL, 0200);
MODULE_PARM_DESC(ios_boost, "write 1: 684 MHz the way the iOS port does it");

static int nano7_init(struct cpufreq_policy *policy)
{
	policy->freq_table = table;
	policy->cpuinfo.transition_latency = 100000;	/* 100 us, not measured */
	policy->cur = nano7_get(0);
	return 0;
}

static struct cpufreq_driver nano7_cpufreq = {
	.name = "nano7",
	.verify = cpufreq_generic_frequency_table_verify,
	.target_index = nano7_target,
	.get = nano7_get,
	.init = nano7_init,
};

static int nano7_cpufreq_probe(struct platform_device *pdev)
{
	struct resource *res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	u32 p1, p2;

	if (!res)
		return -ENODEV;
	/* CLKCON is shared with other drivers: map, don't claim */
	clk = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	if (!clk)
		return -ENOMEM;
	p1 = readl(clk + PLL1_CON);
	p2 = readl(clk + PLL2_CON);
	if (pll_from_reg(p1) == 684000 && pll_from_reg(p2) == 266000)
		dev_info(&pdev->dev, "PLL1 684 MHz, PLL2 266 MHz (as on the iPod)\n");
	else
		dev_info(&pdev->dev, "PLL registers %08x %08x are not the iPod's; assuming PLL1 684, PLL2 266 MHz\n",
			 p1, p2);
	if (!max684)
		table[2].frequency = CPUFREQ_ENTRY_INVALID;
	dev_info(&pdev->dev, "CPU at %u MHz; changes %s, 684 MHz %s\n", nano7_get(0) / 1000,
		 enable ? "on" : "off (parameters/enable)", max684 ? "offered" : "not offered");
	return cpufreq_register_driver(&nano7_cpufreq);
}

static const struct of_device_id nano7_cpufreq_of[] = {
	{ .compatible = "apple,s5l8740-cpufreq" },
	{ }
};

static struct platform_driver nano7_cpufreq_driver = {
	.probe = nano7_cpufreq_probe,
	.driver = { .name = "nano7-cpufreq", .of_match_table = nano7_cpufreq_of },
};
builtin_platform_driver(nano7_cpufreq_driver);
