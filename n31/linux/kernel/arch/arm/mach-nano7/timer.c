// SPDX-License-Identifier: GPL-2.0-only
/*
 * iPod nano 7G (S5L8740) timer block at 0x3c700000, set up the way the iOS
 * kernel does it on the iPod (xnu/pexpert/arm/pe_s5l8740_n31.c:
 * S5L8740_interrupt_init, S5L8740_timebase_init, S5L8740_timer_enabled,
 * S5L8740_handle_interrupt).
 *
 * Clocksource, sched_clock and udelay: the free-running 1 MHz counter
 * (+0x80 high word, +0x84 low word; the low word is used).
 *
 * Clock events: channel B (+0x20), periodic only, on VIC0 line 8, as iOS
 * uses it. The channel counts 16 bits, so one-shot timeouts of any length
 * are not possible; Linux runs a fixed HZ tick instead. Its input clock
 * differs: NanoEmu ticks at 3 MHz (PRE = 0); the iPod at 12 MHz, which iOS
 * divides by 3 (PRE = 2) to 4 MHz. Like iOS, the iPod is told apart by the
 * LCD controller's first register, which reads 0 only in NanoEmu.
 * CON = 0x70000 | bit 12 (interrupt enable) | bit 6, as iOS writes it;
 * the interrupt is cleared by writing the pending bits 16..18 back.
 *
 * Interrupt controller: the two PL192s are mainline irq-vic. As iOS does,
 * the edge/level glue at 0x38e02000 is reset, the priority mask is opened,
 * the vector addresses are set, and after each tick VIC0's VICADDRESS is
 * read and written to end the interrupt.
 */
#include <linux/clockchips.h>
#include <linux/clocksource.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/sched_clock.h>

#include <asm/delay.h>

#define EMU_HZ		3000000		/* NanoEmu: 3 MHz, PRE 0 */
#define HW_HZ		4000000		/* iPod: 12 MHz / (PRE 2 + 1) */
#define CH_B		0x20
#define CON		0x00
#define CMD		0x04
#define DATA0		0x08
#define PRE		0x10
#define CON_RUN		(0x70000 | BIT(12) | BIT(6))	/* as iOS */
#define CON_PEND	0x70000
#define TSTAT		0x118
#define VIC_INTSELECT	0x00c
#define VIC_SWPRIOMASK	0x024
#define VIC_VECTADDRS	0x100
#define VIC_ADDRESS	0xf00

static void __iomem *tbase, *vic0;
static u32 tmr_hz, tmr_pre;

static unsigned long nano7_delay_read(void)
{
	return readl_relaxed(tbase + 0x84);
}

static struct delay_timer nano7_delay = {
	.read_current_timer = nano7_delay_read,
	.freq = 1000000,
};

static u64 notrace nano7_sched_read(void)
{
	return readl_relaxed(tbase + 0x84);
}

static int nano7_set_periodic(struct clock_event_device *ced)
{
	void __iomem *ch = tbase + CH_B;

	/* S5L8740_timer_enabled(TRUE) */
	writel_relaxed(0, ch + CMD);
	writel_relaxed(tmr_pre, ch + PRE);
	writel_relaxed(DIV_ROUND_CLOSEST(tmr_hz, HZ), ch + DATA0);
	writel_relaxed(CON_RUN, ch + CON);
	writel(3, ch + CMD);			/* start + clear */
	return 0;
}

static int nano7_shutdown(struct clock_event_device *ced)
{
	/* S5L8740_timer_enabled(FALSE) */
	writel_relaxed(0, tbase + CH_B + CMD);
	writel(CON_PEND, tbase + CH_B + CON);
	return 0;
}

static struct clock_event_device nano7_ced = {
	.name			= "nano7-timer",
	.features		= CLOCK_EVT_FEAT_PERIODIC,
	.rating			= 300,
	.set_state_periodic	= nano7_set_periodic,
	.set_state_shutdown	= nano7_shutdown,
	.tick_resume		= nano7_shutdown,
};

static irqreturn_t nano7_timer_irq(int irq, void *dev_id)
{
	void __iomem *ch = tbase + CH_B;
	u32 con = readl_relaxed(ch + CON);

	if (!(con & CON_PEND))
		return IRQ_NONE;
	writel(con | CON_PEND, ch + CON);	/* ack channel B, as iOS */
	readl(vic0 + VIC_ADDRESS);		/* end of interrupt, as iOS */
	writel(0, vic0 + VIC_ADDRESS);
	nano7_ced.event_handler(&nano7_ced);
	return IRQ_HANDLED;
}

static int __init nano7_timer_init(struct device_node *np)
{
	static const u16 chans[] = { 0x00, 0x20, 0x40, 0x60, 0xa0, 0xc0, 0xe0, 0x100 };
	int irq, i, ret;

	void __iomem *vic1, *edge, *lcd;
	bool real_hw;

	tbase = of_iomap(np, 0);
	vic0 = of_iomap(np, 1);
	vic1 = of_iomap(np, 2);
	edge = of_iomap(np, 3);
	lcd = of_iomap(np, 4);
	if (!tbase || !vic0 || !vic1 || !edge || !lcd)
		return -ENXIO;
	real_hw = readl(lcd) != 0;		/* n31_is_real_hw() */
	iounmap(lcd);
	tmr_hz = real_hw ? HW_HZ : EMU_HZ;
	tmr_pre = real_hw ? 2 : 0;

	/* S5L8740_interrupt_init(): the VIC side mainline does not cover */
	writel(0, edge + 0x00);
	writel(0, edge + 0x04);
	writel(0xffffffff, edge + 0x08);
	writel(0xffffffff, edge + 0x0c);
	iounmap(edge);
	writel(0, vic0 + VIC_INTSELECT);
	writel(0, vic1 + VIC_INTSELECT);
	writel(0xffff, vic0 + VIC_SWPRIOMASK);
	writel(0xffff, vic1 + VIC_SWPRIOMASK);
	for (i = 0; i < 32; i++) {
		writel(i, vic0 + VIC_VECTADDRS + i * 4);
		writel(32 + i, vic1 + VIC_VECTADDRS + i * 4);
	}
	iounmap(vic1);

	for (i = 0; i < ARRAY_SIZE(chans); i++) {
		writel_relaxed(0, tbase + chans[i] + CMD);
		writel_relaxed(i < 4 ? CON_PEND : 0, tbase + chans[i] + CON);
	}
	writel(0xffffffff, tbase + TSTAT);

	sched_clock_register(nano7_sched_read, 32, 1000000);
	register_current_timer_delay(&nano7_delay);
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
	clockevents_config_and_register(&nano7_ced, tmr_hz, 100, 0xffff);
	pr_info("nano7: %s, tick %d Hz from %u Hz (PRE %u) on IRQ %d, clocksource 1 MHz\n",
		real_hw ? "iPod" : "NanoEmu", HZ, tmr_hz, tmr_pre, irq);
	return 0;
}
TIMER_OF_DECLARE(nano7_timer, "apple,s5l8740-timer", nano7_timer_init);
