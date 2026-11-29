// SPDX-License-Identifier: GPL-2.0-only
/*
 * USB for the iPod nano 7G: the glue between the SoC and mainline Linux's
 * dwc2 driver (Synopsys DesignWare USB 2.0, at 0x38400000), used only as
 * a USB device (gadget), for a serial console over the dock cable.
 *
 * Off by default. Nothing here touches the hardware until
 *   echo 1 > /sys/module/nano7_usb/parameters/enable
 * (or nano7_usb.enable=1 on the kernel command line), and dwc2 is bound
 * to the controller ("usbserial on" in the initramfs does both). Before
 * that, dwc2 waits ("deferred") because the PHY below is not offered.
 *
 * What is known, and where from:
 * - The controller's power-up, as the iOS kernel's own driver for this
 *   iPod does it (n31_usb_blk.c in this repository, dwc2_hardware_init)
 *   and as the boot ROM does (NanoOS src/usb.c, which names the boot ROM
 *   addresses and the RetailOS clock-gate table): clear clock gate bits
 *   CLKCON+0x4c bit 3 and CLKCON+0x48 bit 2 (a set bit is clock off),
 *   PCGCCTL = 0, then the PHY at 0x3c400000: +0x00 = 0 (power on), +0x08
 *   = 1 then 0 (reset pulse), +0x1c = 6, +0x04 = 1 (clock), +0x34 = 4,
 *   1 ms, then wait for +0x28 bit 5 (ready). The same values, the same
 *   order and the same waits are used here (phy_init below). The PHY trim
 *   from fuses that the boot ROM also does is skipped by both, as here.
 * - Slave (PIO) FIFO mode, no DMA, a 16-bit UTMI+ PHY and the FIFO split:
 *   as the iOS driver (see the dwc2 parameters for "apple,s5l8740-otg",
 *   kernel/0002-usb-dwc2-s5l8740-params.patch).
 *
 * What is not known: the controller's interrupt line. The sources
 * disagree (one names IRQ 16, which another, confirmed, gives to the
 * audio DMA engine), so it is not used. Like the iOS driver, the
 * controller is polled: this glue is an interrupt controller with one
 * interrupt that is raised, every timer tick (10 ms) while dwc2 has it
 * enabled, if the core has an unmasked event pending.
 *
 * How to turn the PHY and the clocks off again is not known either (the
 * iOS driver never does), so they stay on until the iPod restarts; dwc2
 * disconnects from the computer (DCTL soft disconnect) when it is unbound.
 */
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>


/* dwc2 core registers read by the poll (never written here) */
#define GAHBCFG		0x008
#define GAHBCFG_GLBL_INTR_EN	BIT(0)
#define GINTSTS		0x014
#define GINTMSK		0x018
#define PCGCCTL		0xe00

/* PHY (0x3c400000), as the iOS driver and the boot ROM */
#define OPHYPWR		0x00
#define OPHYCLK		0x04
#define ORSTCON		0x08
#define PHY_1C		0x1c
#define PHY_28		0x28
#define PHY_28_READY	BIT(5)
#define PHY_34		0x34

/* clock gates, offsets from CLKCON+0x48 (a set bit is clock off) */
#define GATE_48		0x0
#define GATE_48_BIT	BIT(2)
#define GATE_4C		0x4
#define GATE_4C_BIT	BIT(3)

#define POLL_NS		(10 * NSEC_PER_MSEC)

struct nano7_usb {
	struct device *dev;
	void __iomem *otg, *phy, *gates;
	struct phy *uphy;
	struct phy_provider *provider;
	struct irq_domain *domain;
	struct hrtimer poll;
	bool polling;
	unsigned long polls, raised;
};

static struct nano7_usb *the_usb;
static DEFINE_MUTEX(nano7_usb_lock);
static bool enable;

/* ---- the PHY ---------------------------------------------------------- */

static int nano7_phy_init(struct phy *phy)
{
	struct nano7_usb *u = phy_get_drvdata(phy);
	u32 v;
	int ret;

	writel(readl(u->gates + GATE_4C) & ~GATE_4C_BIT, u->gates + GATE_4C);
	writel(readl(u->gates + GATE_48) & ~GATE_48_BIT, u->gates + GATE_48);
	dsb(sy);

	writel(0, u->otg + PCGCCTL);
	udelay(10);
	writel(0, u->phy + OPHYPWR);
	udelay(10);
	writel(1, u->phy + ORSTCON);
	udelay(10);
	writel(0, u->phy + ORSTCON);
	udelay(10);
	writel(6, u->phy + PHY_1C);
	writel(1, u->phy + OPHYCLK);
	writel(4, u->phy + PHY_34);
	mdelay(1);

	/* the iOS driver waits up to 50 ms and goes on either way */
	ret = readl_poll_timeout_atomic(u->phy + PHY_28, v, v & PHY_28_READY, 10, 50000);
	if (ret)
		dev_warn(u->dev, "PHY not ready after 50 ms (%08x); going on, as iOS does\n", v);
	else
		dev_info(u->dev, "PHY ready\n");
	return 0;
}

static int nano7_phy_exit(struct phy *phy)
{
	struct nano7_usb *u = phy_get_drvdata(phy);

	/* the PHY and the clocks stay on: iOS's way to turn them off is not known */
	dev_info(u->dev, "PHY released (stays powered until restart)\n");
	return 0;
}

static const struct phy_ops nano7_phy_ops = {
	.init = nano7_phy_init,
	.exit = nano7_phy_exit,
	.owner = THIS_MODULE,
};

/* ---- the polled interrupt ------------------------------------------- */

static enum hrtimer_restart nano7_usb_poll(struct hrtimer *t)
{
	struct nano7_usb *u = container_of(t, struct nano7_usb, poll);

	u->polls++;
	if ((readl(u->otg + GAHBCFG) & GAHBCFG_GLBL_INTR_EN) &&
	    (readl(u->otg + GINTSTS) & readl(u->otg + GINTMSK))) {
		u->raised++;
		generic_handle_domain_irq_safe(u->domain, 0);
	}
	if (!u->polling)
		return HRTIMER_NORESTART;	/* masked from inside the handler */
	hrtimer_forward_now(t, ns_to_ktime(POLL_NS));
	return HRTIMER_RESTART;
}

static void nano7_irq_unmask(struct irq_data *d)
{
	struct nano7_usb *u = irq_data_get_irq_chip_data(d);

	if (!u->polling) {
		u->polling = true;
		hrtimer_start(&u->poll, ns_to_ktime(POLL_NS), HRTIMER_MODE_REL);
	}
}

static void nano7_irq_mask(struct irq_data *d)
{
	struct nano7_usb *u = irq_data_get_irq_chip_data(d);

	if (u->polling) {
		u->polling = false;
		hrtimer_try_to_cancel(&u->poll);
	}
}

static struct irq_chip nano7_usb_irq_chip = {
	.name = "nano7-usb-poll",
	.irq_mask = nano7_irq_mask,
	.irq_unmask = nano7_irq_unmask,
	.irq_disable = nano7_irq_mask,
	.irq_enable = nano7_irq_unmask,
};

static int nano7_usb_irq_map(struct irq_domain *d, unsigned int virq, irq_hw_number_t hw)
{
	irq_set_chip_data(virq, d->host_data);
	irq_set_chip_and_handler(virq, &nano7_usb_irq_chip, handle_simple_irq);
	irq_set_noprobe(virq);
	return 0;
}

static const struct irq_domain_ops nano7_usb_irq_ops = {
	.map = nano7_usb_irq_map,
	.xlate = irq_domain_xlate_onecell,
};

/* ---- on / off ----------------------------------------------------------- */

static int nano7_usb_offer(struct nano7_usb *u, bool on)
{
	if (on && !u->provider) {
		/*
		 * dwc2 goes on without a PHY it cannot find, and would then
		 * touch the controller with its clocks off; so the PHY must be
		 * findable the way dwc2 looks for it before it is offered.
		 */
		struct of_phandle_args args = { .np = u->dev->of_node };
		struct phy *found = of_phy_simple_xlate(u->dev, &args);

		if (IS_ERR(found) || found != u->uphy) {
			dev_err(u->dev, "PHY not findable; USB stays off\n");
			return -ENODEV;
		}
		u->provider = of_phy_provider_register(u->dev, of_phy_simple_xlate);
		if (IS_ERR(u->provider)) {
			int ret = PTR_ERR(u->provider);

			u->provider = NULL;
			return ret;
		}
		dev_info(u->dev, "USB on: PHY offered to dwc2 (bind it to start)\n");
	} else if (!on && u->provider) {
		if (u->uphy->init_count > 0)
			return -EBUSY;	/* unbind dwc2 first */
		of_phy_provider_unregister(u->provider);
		u->provider = NULL;
		dev_info(u->dev, "USB off\n");
	}
	return 0;
}

static int enable_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int ret = kstrtobool(val, &on);

	if (ret)
		return ret;
	mutex_lock(&nano7_usb_lock);
	if (the_usb)
		ret = nano7_usb_offer(the_usb, on);
	if (!ret)
		enable = on;
	mutex_unlock(&nano7_usb_lock);
	return ret;
}

static const struct kernel_param_ops enable_ops = {
	.set = enable_set,
	.get = param_get_bool,
};
module_param_cb(enable, &enable_ops, &enable, 0644);
MODULE_PARM_DESC(enable, "offer the USB PHY to dwc2 (default off)");

static int polls_get(char *buf, const struct kernel_param *kp)
{
	struct nano7_usb *u = the_usb;

	return sysfs_emit(buf, "%lu %lu\n", u ? u->polls : 0, u ? u->raised : 0);
}

static const struct kernel_param_ops polls_ops = { .get = polls_get };
module_param_cb(polls, &polls_ops, NULL, 0444);
MODULE_PARM_DESC(polls, "timer polls and interrupts raised");

static int nano7_usb_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct nano7_usb *u;
	struct resource *r;
	void __iomem **maps[3];
	int i, ret;

	u = devm_kzalloc(dev, sizeof(*u), GFP_KERNEL);
	if (!u)
		return -ENOMEM;
	u->dev = dev;
	maps[0] = &u->phy;
	maps[1] = &u->otg;
	maps[2] = &u->gates;
	/* mapped, not claimed: dwc2 claims the controller, cpufreq shares CLKCON */
	for (i = 0; i < 3; i++) {
		r = platform_get_resource(pdev, IORESOURCE_MEM, i);
		if (!r)
			return -EINVAL;
		*maps[i] = devm_ioremap(dev, r->start, resource_size(r));
		if (!*maps[i])
			return -ENOMEM;
	}
	u->uphy = devm_phy_create(dev, dev->of_node, &nano7_phy_ops);
	if (IS_ERR(u->uphy))
		return PTR_ERR(u->uphy);
	phy_set_drvdata(u->uphy, u);
	hrtimer_setup(&u->poll, nano7_usb_poll, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	u->domain = irq_domain_create_linear(of_fwnode_handle(dev->of_node), 1,
					     &nano7_usb_irq_ops, u);
	if (!u->domain)
		return -ENOMEM;

	mutex_lock(&nano7_usb_lock);
	the_usb = u;
	ret = enable ? nano7_usb_offer(u, true) : 0;
	mutex_unlock(&nano7_usb_lock);
	dev_info(dev, "USB device mode %s (polled every 10 ms when on)\n",
		 enable ? "on" : "off (nano7_usb.enable)");
	return ret;
}

static const struct of_device_id nano7_usb_of_match[] = {
	{ .compatible = "apple,s5l8740-usb-glue" },
	{ }
};

static struct platform_driver nano7_usb_driver = {
	.probe = nano7_usb_probe,
	.driver = {
		.name = "nano7-usb",
		.of_match_table = nano7_usb_of_match,
		.suppress_bind_attrs = true,
	},
};
/* after the PHY class exists (drivers/phy is a device_initcall too, and
 * arch/ is linked first) */
static int __init nano7_usb_init(void)
{
	return platform_driver_register(&nano7_usb_driver);
}
late_initcall(nano7_usb_init);
