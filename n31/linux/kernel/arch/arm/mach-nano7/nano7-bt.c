// SPDX-License-Identifier: GPL-2.0-only
/*
 * Bluetooth for the iPod nano 7G: UART1 (0x3db00000) with the Broadcom
 * BCM2076B1 behind it, for mainline Linux's hci_uart + hci_bcm + btbcm.
 *
 * Off by default. Nothing here touches the hardware until
 *   echo 1 > /sys/module/nano7_bt/parameters/enable
 * ("bt on" in the initramfs). Then the UART is offered to Linux as
 * ttyBT0 with the device tree's bluetooth node on it, hci_bcm binds,
 * switches the chip on through the power line below and sets it up.
 * "echo 0" takes the port away again: hci_bcm lets go, the chip is held
 * in reset.
 *
 * Where each step comes from: the iOS kernel's driver for this iPod
 * (xnu/.../N31Peripherals.cpp in this repository, n31_bt_hw_init and
 * n31_bt_uart_*), which brought the chip up on the iPod:
 * - power: PMU (I2C1, address 0x73) registers 0x52 = 0xea and 0x56 = 0x49
 *   (the chip's supplies), 20 ms, then the reset register 0x4b = 0x09
 *   (held), 60 ms, 0x4b = 0x0b (released), 20 ms; each write read back.
 *   The wake pin is GPIO 70 (driven high, pull-up). Off: 0x4b = 0x09 (the
 *   iOS kernel does the same when Bluetooth is off; how to turn the
 *   supplies off is not known, so they are left as they are).
 * - UART: clock gates CLKCON+0x4c bit 29 and CLKCON+0x6c bit 8 (a set bit
 *   is clock off); pins 78 TX, 79 RX, 80 RTS, 81 CTS (function 2, RTS held
 *   high until the FIFOs are ready), pull-ups on 78 and 81; line control
 *   3 (8N1), control 0x405, FIFO control 7, modem control 0x11 (automatic
 *   RTS/CTS flow control), status write-1-to-clear 0x170.
 * - Speed: divisor = (clock + 8 x baud) / (16 x baud) - 1 at +0x28, +0x2c
 *   cleared, with the clock from CLKCON+0x10 (24 MHz / (d1 x d2), used
 *   only when its source field is 0). 750,000 baud is exact (divisor 1);
 *   the iOS BlueTool uses it for A2DP, and so does the device tree here.
 * - Data: +0x10 bit 0 = a byte to read at +0x24; +0x18 bit 9 = TX FIFO
 *   full, else write a byte to +0x20.
 *
 * No interrupt is used: like the iOS driver, the UART is polled, at the
 * kernel's tick (10 ms), only while the port is open. Automatic flow
 * control keeps the chip from overrunning the receive FIFO between polls.
 * The FIFOs hold 16 bytes, so sending byte by byte at that rate would be
 * far too slow for music; bytes to send go to the UART by DMA instead, as
 * RetailOS does it (NanoEmu's notes on RetailOS: DMA engine 1, request 4
 * for UART1 TX; control +0x04 | 0x0c for TX DMA). One transfer of up to
 * 1 KB at a time, on engine 1 channel 4 (the sound uses channels 2 and 3),
 * 8-bit elements, the same register layout as the sound's (audio.c);
 * the engine's completion bit 4 says when it is done. nano7_bt.tx_dma=0
 * sends from the CPU instead (16 bytes per poll).
 */
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/gpio/driver.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/serial_core.h>
#include <linux/tty.h>
#include <linux/tty_flip.h>

#include "nano7-pmu.h"

#define ULCON		0x00
#define UCON		0x04
#define UFCON		0x08
#define UMCON		0x0c
#define USTAT		0x10
#define USTAT_RXDATA	BIT(0)
#define UFSTAT		0x18
#define UFSTAT_TXFULL	BIT(9)
#define UTXH		0x20
#define URXH		0x24
#define UBRDIV		0x28
#define UBRFRAC		0x2c

#define PIN_WAKE	70
#define PIN_TX		78
#define PIN_RX		79
#define PIN_RTS		80
#define PIN_CTS		81

#define PMU_BT_RAIL1	0x52
#define PMU_BT_RAIL2	0x56
#define PMU_BT_RESET	0x4b
#define PMU_RESET_HOLD	0x09
#define PMU_RESET_RUN	0x0b

#define POLL_NS		(10 * NSEC_PER_MSEC)

/* DMA engine 1 (0x38200000), channel 4 */
#define DMA_STATUS	0x04
#define DMA_ACKR	0x08
#define DMA_CH		0x180		/* 0x100 + 0x20 * 4 */
#define DMA_BIT		BIT(4)
#define DMA_CFG_8BIT_TX	0x84009000u	/* source increment, 8-bit, as audio's 16-bit 0x84249000 */
#define DMA_GO_UART1_TX	0x8901u		/* run, mem->periph, request 4 */
#define DMA_CHUNK	1024
#define UCON_TX_DMA	0x0c

struct nano7_bt {
	struct device *dev;
	void __iomem *uart, *clk, *gpio, *dma;
	phys_addr_t uart_phys;
	u8 *txbuf;
	dma_addr_t txbuf_dma;
	bool dma_busy;
	unsigned long dma_since, dma_runs, dma_timeouts;
	struct uart_port port;
	struct gpio_chip gc;
	struct hrtimer poll;
	struct mutex lock;		/* enable and power */
	bool registered, powered, open, uart_ready;
	u32 baud;
	unsigned long rx_bytes, tx_bytes, polls;
};

static struct nano7_bt *the_bt;
static bool enable;
static bool tx_dma = true;
module_param(tx_dma, bool, 0444);
MODULE_PARM_DESC(tx_dma, "send by DMA (default) or from the CPU, 16 bytes per poll");

static struct uart_driver nano7_bt_uart = {
	.owner = THIS_MODULE,
	.driver_name = "nano7-bt",
	.dev_name = "ttyBT",
	.nr = 1,
};

/* ---- GPIO pins and clocks, as the iOS driver ---- */

static void pin_cmd(struct nano7_bt *b, unsigned int p, u32 cmd)
{
	u32 bit = BIT(p & 7), oe_off = (p >> 3) * 0x20 + 0x14, oe;

	oe = readl(b->gpio + oe_off);
	writel(cmd ? (oe | bit) : (oe & ~bit), b->gpio + oe_off);
	writel(((p >> 3) << 16) | ((p & 7) << 8) | cmd, b->gpio + 0x1e0);
}

static void pin_pull_up(struct nano7_bt *b, unsigned int p)
{
	u32 off = (p >> 3) * 0x20 + 0x0c;

	writel(readl(b->gpio + off) | BIT(p & 7), b->gpio + off);
}

static void set_baud(struct nano7_bt *b, u32 baud)
{
	u32 c10 = readl(b->clk + 0x10), clk_hz, div;

	if (!baud)
		return;
	b->baud = baud;
	if ((c10 >> 28) & 3) {
		/* as the iOS driver: only the 24 MHz source is known */
		dev_warn_once(b->dev, "UART1 clock source %u not known, divisor left at %#x\n",
			      (c10 >> 28) & 3, readl(b->uart + UBRDIV));
		return;
	}
	clk_hz = 24000000 / ((((c10 >> 16) & 15) + 1) * (((c10 >> 20) & 15) + 1));
	div = (clk_hz + 8 * baud) / (16 * baud);
	if (div)
		div--;
	writel(0, b->uart + UBRFRAC);
	writel(div, b->uart + UBRDIV);
	dev_info(b->dev, "UART1 %u baud (clock %u Hz, divisor %u)\n", baud, clk_hz, div);
}

static void uart_hw_init(struct nano7_bt *b)
{
	unsigned int i;

	writel(readl(b->clk + 0x4c) & ~BIT(29), b->clk + 0x4c);
	writel(readl(b->clk + 0x6c) & ~BIT(8), b->clk + 0x6c);
	pin_cmd(b, PIN_TX, 2);
	pin_cmd(b, PIN_RX, 2);
	pin_cmd(b, PIN_RTS, 0xf);	/* RTS high until the FIFOs are ready */
	pin_cmd(b, PIN_CTS, 2);
	pin_pull_up(b, PIN_TX);
	pin_pull_up(b, PIN_CTS);
	writel(3, b->uart + ULCON);
	writel(0x405 | (tx_dma ? UCON_TX_DMA : 0), b->uart + UCON);
	writel(7, b->uart + UFCON);
	writel(0x11, b->uart + UMCON);
	writel(0x170, b->uart + USTAT);
	set_baud(b, 115200);
	pin_cmd(b, PIN_RTS, 2);
	usleep_range(15000, 16000);
	for (i = 0; i < 256 && (readl(b->uart + USTAT) & USTAT_RXDATA); i++)
		readl(b->uart + URXH);
	b->uart_ready = true;
}

/* ---- the chip's power line and wake pin, as a GPIO chip for hci_bcm ---- */

static int bt_power(struct nano7_bt *b, bool on)
{
	if (on == b->powered)
		return 0;
	if (!on) {
		if (!nano7_pmu_set_verify(PMU_BT_RESET, PMU_RESET_HOLD))
			dev_err(b->dev, "PMU: could not hold the chip in reset\n");
		b->powered = false;
		b->baud = 0;		/* the chip is back at 115200 */
		dev_info(b->dev, "chip held in reset\n");
		return 0;
	}
	pin_cmd(b, PIN_WAKE, 0xf);
	pin_pull_up(b, PIN_WAKE);
	if (!nano7_pmu_set_verify(PMU_BT_RAIL1, 0xea) ||
	    !nano7_pmu_set_verify(PMU_BT_RAIL2, 0x49)) {
		dev_err(b->dev, "PMU: Bluetooth supplies not set\n");
		return -EIO;
	}
	msleep(20);
	if (!nano7_pmu_set_verify(PMU_BT_RESET, PMU_RESET_HOLD)) {
		dev_err(b->dev, "PMU: reset not held\n");
		return -EIO;
	}
	msleep(60);
	if (!nano7_pmu_set_verify(PMU_BT_RESET, PMU_RESET_RUN)) {
		dev_err(b->dev, "PMU: reset not released\n");
		return -EIO;
	}
	msleep(20);
	b->powered = true;
	dev_info(b->dev, "chip powered (supplies on, reset released)\n");
	return 0;
}

static int bt_gpio_get(struct gpio_chip *gc, unsigned int off)
{
	struct nano7_bt *b = gpiochip_get_data(gc);

	return off == 0 ? b->powered : 1;
}

static int bt_gpio_set(struct gpio_chip *gc, unsigned int off, int val)
{
	struct nano7_bt *b = gpiochip_get_data(gc);

	if (off == 0)
		return bt_power(b, val);
	/* wake: kept high while powered (the iOS driver never lowers it
	 * while Bluetooth is in use) */
	if (b->powered || val)
		pin_cmd(b, PIN_WAKE, 0xf);
	return 0;
}

static int bt_gpio_dir_out(struct gpio_chip *gc, unsigned int off, int val)
{
	return bt_gpio_set(gc, off, val);
}

static int bt_gpio_get_dir(struct gpio_chip *gc, unsigned int off)
{
	return GPIO_LINE_DIRECTION_OUT;
}

/* ---- the UART ---- */

/* port lock held */
static void bt_dma_check(struct nano7_bt *b)
{
	if (!b->dma_busy)
		return;
	if (readl(b->dma + DMA_STATUS) & DMA_BIT) {
		writel(DMA_BIT, b->dma + DMA_ACKR);
		b->dma_busy = false;
	} else if (time_after(jiffies, b->dma_since + msecs_to_jiffies(500))) {
		writel(0, b->dma + DMA_CH + 0x10);
		writel(DMA_BIT, b->dma + DMA_ACKR);
		b->dma_busy = false;
		b->dma_timeouts++;
		dev_warn_ratelimited(b->dev, "TX DMA did not finish in 500 ms\n");
	}
}

static void bt_tx_chars(struct nano7_bt *b)
{
	struct uart_port *port = &b->port;
	struct tty_port *tport = &port->state->port;
	unsigned int n;
	u8 ch;

	if (!tx_dma) {
		uart_port_tx_flags(port, ch, UART_TX_NOSTOP,
			!(readl(b->uart + UFSTAT) & UFSTAT_TXFULL),
			({ writel(ch, b->uart + UTXH); b->tx_bytes++; }));
		return;
	}
	bt_dma_check(b);
	if (b->dma_busy)
		return;
	n = kfifo_out(&tport->xmit_fifo, b->txbuf, DMA_CHUNK);
	if (n) {
		port->icount.tx += n;
		b->tx_bytes += n;
		writel(0, b->dma + DMA_CH + 0x10);
		writel(DMA_BIT, b->dma + DMA_ACKR);
		writel(b->txbuf_dma, b->dma + DMA_CH + 0x00);
		writel(b->uart_phys + UTXH, b->dma + DMA_CH + 0x04);
		writel(0, b->dma + DMA_CH + 0x08);
		writel(DMA_CFG_8BIT_TX, b->dma + DMA_CH + 0x0c);
		writel(n, b->dma + DMA_CH + 0x14);
		wmb();
		writel(DMA_GO_UART1_TX, b->dma + DMA_CH + 0x10);
		b->dma_busy = true;
		b->dma_since = jiffies;
		b->dma_runs++;
	}
	if (kfifo_len(&tport->xmit_fifo) < WAKEUP_CHARS)
		uart_write_wakeup(port);
}

static enum hrtimer_restart bt_poll(struct hrtimer *t)
{
	struct nano7_bt *b = container_of(t, struct nano7_bt, poll);
	struct uart_port *port = &b->port;
	struct tty_port *tport = &port->state->port;
	unsigned long flags;
	unsigned int n = 0;
	bool busy;

	uart_port_lock_irqsave(port, &flags);
	b->polls++;
	while (n < 512 && (readl(b->uart + USTAT) & USTAT_RXDATA)) {
		u8 c = readl(b->uart + URXH) & 0xff;

		port->icount.rx++;
		tty_insert_flip_char(tport, c, TTY_NORMAL);
		n++;
	}
	b->rx_bytes += n;
	bt_tx_chars(b);
	busy = !kfifo_is_empty(&tport->xmit_fifo) || b->dma_busy;
	uart_port_unlock_irqrestore(port, flags);
	if (n)
		tty_flip_buffer_push(tport);
	if (!b->open)
		return HRTIMER_NORESTART;
	(void)busy;
	hrtimer_forward_now(t, ns_to_ktime(POLL_NS));
	return HRTIMER_RESTART;
}

static unsigned int bt_tx_empty(struct uart_port *port)
{
	struct nano7_bt *b = container_of(port, struct nano7_bt, port);

	/* DMA done and TX FIFO count (bits 4..7; bit 9: full) zero */
	if (b->dma_busy)
		bt_dma_check(b);
	return (b->dma_busy || (readl(b->uart + UFSTAT) & 0x2f0)) ? 0 : TIOCSER_TEMT;
}

static void bt_set_mctrl(struct uart_port *port, unsigned int mctrl) { }

static unsigned int bt_get_mctrl(struct uart_port *port)
{
	return TIOCM_CTS | TIOCM_DSR | TIOCM_CAR;
}

static void bt_stop_tx(struct uart_port *port) { }

static void bt_start_tx(struct uart_port *port)
{
	struct nano7_bt *b = container_of(port, struct nano7_bt, port);

	if (b->open)
		bt_tx_chars(b);
}

static void bt_stop_rx(struct uart_port *port) { }

static int bt_startup(struct uart_port *port)
{
	struct nano7_bt *b = container_of(port, struct nano7_bt, port);

	if (!b->uart_ready)
		uart_hw_init(b);
	b->open = true;
	hrtimer_start(&b->poll, ns_to_ktime(POLL_NS), HRTIMER_MODE_REL);
	return 0;
}

static void bt_shutdown(struct uart_port *port)
{
	struct nano7_bt *b = container_of(port, struct nano7_bt, port);

	unsigned long flags;

	b->open = false;
	hrtimer_cancel(&b->poll);
	uart_port_lock_irqsave(port, &flags);
	if (b->dma_busy) {
		writel(0, b->dma + DMA_CH + 0x10);
		writel(DMA_BIT, b->dma + DMA_ACKR);
		b->dma_busy = false;
	}
	uart_port_unlock_irqrestore(port, flags);
}

static void bt_set_termios(struct uart_port *port, struct ktermios *new,
			   const struct ktermios *old)
{
	struct nano7_bt *b = container_of(port, struct nano7_bt, port);
	unsigned long flags;
	u32 baud;

	baud = uart_get_baud_rate(port, new, old, 9600, 1500000);
	new->c_cflag &= ~(CSIZE | CSTOPB | PARENB);
	new->c_cflag |= CS8;
	uart_port_lock_irqsave(port, &flags);
	writel(new->c_cflag & CRTSCTS ? 0x11 : 0x01, b->uart + UMCON);
	uart_update_timeout(port, new->c_cflag, baud);
	uart_port_unlock_irqrestore(port, flags);
	if (baud != b->baud)
		set_baud(b, baud);
	tty_termios_encode_baud_rate(new, baud, baud);
}

static const char *bt_type(struct uart_port *port)
{
	return "S5L8740 UART1";
}

static void bt_release_port(struct uart_port *port) { }
static int bt_request_port(struct uart_port *port) { return 0; }

static void bt_config_port(struct uart_port *port, int flags)
{
	if (flags & UART_CONFIG_TYPE)
		port->type = PORT_S3C6400;
}

static int bt_verify_port(struct uart_port *port, struct serial_struct *ser)
{
	return -EINVAL;
}

static const struct uart_ops bt_uart_ops = {
	.tx_empty = bt_tx_empty,
	.set_mctrl = bt_set_mctrl,
	.get_mctrl = bt_get_mctrl,
	.stop_tx = bt_stop_tx,
	.start_tx = bt_start_tx,
	.stop_rx = bt_stop_rx,
	.startup = bt_startup,
	.shutdown = bt_shutdown,
	.set_termios = bt_set_termios,
	.type = bt_type,
	.release_port = bt_release_port,
	.request_port = bt_request_port,
	.config_port = bt_config_port,
	.verify_port = bt_verify_port,
};

/* ---- on / off ---- */

static int bt_offer(struct nano7_bt *b, bool on)
{
	int ret = 0;

	mutex_lock(&b->lock);
	if (on && !b->registered) {
		ret = uart_add_one_port(&nano7_bt_uart, &b->port);
		if (!ret) {
			b->registered = true;
			dev_info(b->dev, "Bluetooth on: ttyBT0 offered to hci_bcm\n");
		}
	} else if (!on && b->registered) {
		uart_remove_one_port(&nano7_bt_uart, &b->port);
		b->registered = false;
		bt_power(b, false);	/* in case hci_bcm left it on */
		b->uart_ready = false;
		dev_info(b->dev, "Bluetooth off\n");
	}
	mutex_unlock(&b->lock);
	return ret;
}

static int enable_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int ret = kstrtobool(val, &on);

	if (ret)
		return ret;
	if (the_bt) {
		ret = bt_offer(the_bt, on);
		if (ret)
			return ret;
	}
	enable = on;
	return 0;
}

static const struct kernel_param_ops enable_ops = {
	.set = enable_set,
	.get = param_get_bool,
};
module_param_cb(enable, &enable_ops, &enable, 0644);
MODULE_PARM_DESC(enable, "offer UART1 and the Bluetooth chip to Linux (default off)");

static int stats_get(char *buf, const struct kernel_param *kp)
{
	struct nano7_bt *b = the_bt;

	if (!b)
		return sysfs_emit(buf, "absent\n");
	return sysfs_emit(buf, "powered %d open %d baud %u rx %lu tx %lu polls %lu dma %lu timeouts %lu\n",
			  b->powered, b->open, b->baud, b->rx_bytes, b->tx_bytes, b->polls,
			  b->dma_runs, b->dma_timeouts);
}

static const struct kernel_param_ops stats_ops = { .get = stats_get };
module_param_cb(stats, &stats_ops, NULL, 0444);

static int nano7_bt_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct nano7_bt *b;
	struct resource *res;
	int ret;

	b = devm_kzalloc(dev, sizeof(*b), GFP_KERNEL);
	if (!b)
		return -ENOMEM;
	b->dev = dev;
	mutex_init(&b->lock);
	b->uart = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(b->uart))
		return PTR_ERR(b->uart);
	/* CLKCON and GPIO are shared with other users: map, don't claim */
	res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	b->clk = res ? devm_ioremap(dev, res->start, resource_size(res)) : NULL;
	res = platform_get_resource(pdev, IORESOURCE_MEM, 2);
	b->gpio = res ? devm_ioremap(dev, res->start, resource_size(res)) : NULL;
	/* DMA engine 1 is shared with the sound (channels 2 and 3) */
	res = platform_get_resource(pdev, IORESOURCE_MEM, 3);
	b->dma = res ? devm_ioremap(dev, res->start, resource_size(res)) : NULL;
	if (!b->clk || !b->gpio || !b->dma)
		return -ENOMEM;
	b->uart_phys = platform_get_resource(pdev, IORESOURCE_MEM, 0)->start;
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	b->txbuf = dmam_alloc_coherent(dev, DMA_CHUNK, &b->txbuf_dma, GFP_KERNEL);
	if (!b->txbuf)
		return -ENOMEM;

	b->gc.label = "nano7-bt-power";
	b->gc.parent = dev;
	b->gc.owner = THIS_MODULE;
	b->gc.base = -1;
	b->gc.ngpio = 2;		/* 0: power (reset released), 1: wake */
	b->gc.can_sleep = true;
	b->gc.get = bt_gpio_get;
	b->gc.set = bt_gpio_set;
	b->gc.direction_output = bt_gpio_dir_out;
	b->gc.get_direction = bt_gpio_get_dir;
	ret = devm_gpiochip_add_data(dev, &b->gc, b);
	if (ret)
		return ret;

	hrtimer_setup(&b->poll, bt_poll, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	b->port.dev = dev;
	b->port.mapbase = b->uart_phys;
	b->port.membase = b->uart;
	b->port.iotype = UPIO_MEM32;
	b->port.ops = &bt_uart_ops;
	b->port.flags = UPF_BOOT_AUTOCONF;
	b->port.fifosize = 16;
	b->port.uartclk = 24000000;
	b->port.line = 0;
	b->port.type = PORT_S3C6400;

	ret = uart_register_driver(&nano7_bt_uart);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, b);
	the_bt = b;
	ret = enable ? bt_offer(b, true) : 0;
	dev_info(dev, "Bluetooth UART1 ready, %s\n", enable ? "on" : "off (nano7_bt.enable)");
	return ret;
}

static const struct of_device_id nano7_bt_of[] = {
	{ .compatible = "apple,s5l8740-bt-uart" },
	{ }
};

static struct platform_driver nano7_bt_driver = {
	.probe = nano7_bt_probe,
	.driver = { .name = "nano7-bt", .of_match_table = nano7_bt_of,
		    .suppress_bind_attrs = true },
};
builtin_platform_driver(nano7_bt_driver);
