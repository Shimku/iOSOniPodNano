// SPDX-License-Identifier: GPL-2.0-only
/*
 * iPod nano 7G (S5L8740) timer block at 0x3c700000.
 *
 * Clocksource and sched_clock: the free-running 1 MHz counter (+0x80 high
 * word, +0x84 low word; the low word is used). Clock events: channel B
 * (+0x20), which counts a fixed 3 MHz tick and raises VIC line 8 each time
 * it reaches DATA0, then starts again. One-shot events stop the channel in
 * the interrupt. Per channel: +0x00 CON (bit 12 interrupt enable, bit 16
 * pending, write 1 to clear), +0x04 CMD (bit 0 run, bit 1 clear counter),
 * +0x08 DATA0, +0x10 prescaler. Channels E..H report pending in TSTAT
 * (+0x118, write 1 to clear). All channels are stopped at start, since the
 * iPod software that ran before may have left some running.
 */
#include <linux/clockchips.h>
#include <linux/clocksource.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/sched_clock.h>

#define TMR_HZ		3000000
#define CH_B		0x20
#define CON		0x00
#define CMD		0x04
#define DATA0		0x08
#define PRE		0x10
#define CON_IE		BIT(12)
#define CON_PEND	BIT(16)
#define TSTAT		0x118

static void __iomem *tbase;
static bool oneshot;

static u64 notrace nano7_sched_read(void)
{
	return readl_relaxed(tbase + 0x84);
}

static void nano7_ch_start(u32 ticks)
{
	void __iomem *ch = tbase + CH_B;

	writel_relaxed(0, ch + CMD);
	writel_relaxed(0, ch + PRE);
	writel_relaxed(ticks, ch + DATA0);
	writel_relaxed(CON_IE | CON_PEND, ch + CON);
	writel(3, ch + CMD);
}

static int nano7_set_next_event(unsigned long delta, struct clock_event_device *ced)
{
	oneshot = true;
	nano7_ch_start(delta);
	return 0;
}

static int nano7_set_periodic(struct clock_event_device *ced)
{
	oneshot = false;
	nano7_ch_start(DIV_ROUND_CLOSEST(TMR_HZ, HZ));
	return 0;
}

static int nano7_shutdown(struct clock_event_device *ced)
{
	writel_relaxed(0, tbase + CH_B + CMD);
	writel(CON_PEND, tbase + CH_B + CON);
	return 0;
}

static struct clock_event_device nano7_ced = {
	.name			= "nano7-timer",
	.features		= CLOCK_EVT_FEAT_PERIODIC | CLOCK_EVT_FEAT_ONESHOT,
	.rating			= 300,
	.set_next_event		= nano7_set_next_event,
	.set_state_periodic	= nano7_set_periodic,
	.set_state_oneshot	= nano7_shutdown,
	.set_state_shutdown	= nano7_shutdown,
	.tick_resume		= nano7_shutdown,
};

static irqreturn_t nano7_timer_irq(int irq, void *dev_id)
{
	void __iomem *ch = tbase + CH_B;
	u32 con = readl_relaxed(ch + CON);

	if (!(con & CON_PEND))
		return IRQ_NONE;
	writel_relaxed(con, ch + CON);		/* clears the pending bit */
	if (oneshot)
		writel_relaxed(0, ch + CMD);
	nano7_ced.event_handler(&nano7_ced);
	return IRQ_HANDLED;
}

static int __init nano7_timer_init(struct device_node *np)
{
	static const u16 chans[] = { 0x00, 0x20, 0x40, 0x60, 0xa0, 0xc0, 0xe0, 0x100 };
	int irq, i, ret;

	tbase = of_iomap(np, 0);
	if (!tbase)
		return -ENXIO;
	for (i = 0; i < ARRAY_SIZE(chans); i++) {
		writel_relaxed(0, tbase + chans[i] + CMD);
		writel_relaxed(i < 4 ? 0x70000 : 0, tbase + chans[i] + CON);
	}
	writel(0xffffffff, tbase + TSTAT);

	sched_clock_register(nano7_sched_read, 32, 1000000);
	ret = clocksource_mmio_init(tbase + 0x84, "nano7-us", 1000000, 300, 32,
				    clocksource_mmio_readl_up);
	if (ret)
		return ret;

	irq = irq_of_parse_and_map(np, 0);
	if (!irq)
		return -EINVAL;
	ret = request_irq(irq, nano7_timer_irq, IRQF_TIMER, "nano7-timer", NULL);
	if (ret)
		return ret;
	nano7_ced.cpumask = cpu_possible_mask;
	nano7_ced.irq = irq;
	clockevents_config_and_register(&nano7_ced, TMR_HZ, 100, 0xffffffff);
	pr_info("nano7: timer at 3 MHz on IRQ %d, clocksource 1 MHz\n", irq);
	return 0;
}
TIMER_OF_DECLARE(nano7_timer, "apple,s5l8740-timer", nano7_timer_init);
