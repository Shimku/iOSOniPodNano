// SPDX-License-Identifier: GPL-2.0-only
/*
 * iPod nano 7G: UART3 (0x3dd00000, Samsung-style registers) as a polled
 * console, and restart through the watchdog.
 *
 * The console is an hvc device (/dev/hvc0) without an interrupt: hvc polls
 * for input. Output waits while UFSTAT bit 9 (TX FIFO full) is set; input
 * is read from URXH while UTRSTAT bit 0 (data ready) is set. The same port
 * is also an earlycon ("earlycon" with stdout-path pointing at it).
 *
 * Restart writes 0x00100000 to the watchdog at 0x3c800000, the same write
 * the iOS kernel uses for a reboot, so the iPod starts its own software.
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/reboot.h>
#include <linux/serial_core.h>
#include "../../../drivers/tty/hvc/hvc_console.h"

#define UTRSTAT		0x10
#define UFSTAT		0x18
#define UTXH		0x20
#define URXH		0x24
#define TX_FULL		BIT(9)
#define RX_READY	BIT(0)

static void __iomem *ubase;

static void nano7_tx(void __iomem *base, u8 c)
{
	int i;

	for (i = 0; i < 100000 && (readl_relaxed(base + UFSTAT) & TX_FULL); i++)
		cpu_relax();
	writel_relaxed(c, base + UTXH);
}

/* ---- earlycon ---- */
static void nano7_early_putc(struct uart_port *port, unsigned char c)
{
	nano7_tx(port->membase, c);
}

static void nano7_early_write(struct console *con, const char *s, unsigned int n)
{
	struct earlycon_device *dev = con->data;

	uart_console_write(&dev->port, s, n, nano7_early_putc);
}

static int __init nano7_early_setup(struct earlycon_device *dev, const char *opt)
{
	if (!dev->port.membase)
		return -ENODEV;
	dev->con->write = nano7_early_write;
	return 0;
}
OF_EARLYCON_DECLARE(nano7, "apple,s5l8740-uart", nano7_early_setup);

/* ---- hvc console ---- */
static ssize_t nano7_put_chars(u32 vt, const u8 *buf, size_t count)
{
	size_t i;

	for (i = 0; i < count; i++)
		nano7_tx(ubase, buf[i]);
	return count;
}

static ssize_t nano7_get_chars(u32 vt, u8 *buf, size_t count)
{
	size_t i = 0;

	while (i < count && (readl_relaxed(ubase + UTRSTAT) & RX_READY))
		buf[i++] = readl_relaxed(ubase + URXH) & 0xff;
	return i;
}

static const struct hv_ops nano7_hv_ops = {
	.get_chars = nano7_get_chars,
	.put_chars = nano7_put_chars,
};

static int nano7_uart_probe(struct platform_device *pdev)
{
	struct hvc_struct *hp;

	ubase = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(ubase))
		return PTR_ERR(ubase);
	hvc_instantiate(0, 0, &nano7_hv_ops);
	hp = hvc_alloc(0, 0, &nano7_hv_ops, 256);	/* no IRQ: polled */
	return PTR_ERR_OR_ZERO(hp);
}

static const struct of_device_id nano7_uart_of[] = {
	{ .compatible = "apple,s5l8740-uart" },
	{ }
};

static struct platform_driver nano7_uart_driver = {
	.probe = nano7_uart_probe,
	.driver = { .name = "nano7-uart", .of_match_table = nano7_uart_of },
};
builtin_platform_driver(nano7_uart_driver);

/* ---- restart ---- */
static void __iomem *wbase;

static int nano7_restart(struct sys_off_data *data)
{
	/* n31_wdt_reboot(): interrupts off, one write, wait */
	local_irq_disable();
	local_fiq_disable();
	writel(0x00100000, wbase);
	dsb(sy);
	for (;;)
		wfi();
	return NOTIFY_DONE;
}

static int nano7_wdt_probe(struct platform_device *pdev)
{
	wbase = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(wbase))
		return PTR_ERR(wbase);
	return devm_register_restart_handler(&pdev->dev, nano7_restart, NULL);
}

static const struct of_device_id nano7_wdt_of[] = {
	{ .compatible = "apple,s5l8740-wdt" },
	{ }
};

static struct platform_driver nano7_wdt_driver = {
	.probe = nano7_wdt_probe,
	.driver = { .name = "nano7-wdt", .of_match_table = nano7_wdt_of },
};
builtin_platform_driver(nano7_wdt_driver);
