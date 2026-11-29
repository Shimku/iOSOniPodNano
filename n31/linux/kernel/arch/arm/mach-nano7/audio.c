// SPDX-License-Identifier: GPL-2.0
/*
 * Headphone output of the iPod nano 7G (S5L8740) as an ALSA sound card.
 *
 * Same hardware steps as the iOS kernel's audio driver in this repository
 * (xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/N31Peripherals.cpp:
 * n31_audio_hw_init, n31_i2s0_start_ring, n31_i2s0_stop_ring,
 * n31_codec_set_volume, n31_codec_set_mute, IOAudio2Device::onTick):
 *  - the codec (driver key 0x4281) is on serial port 0 (SPI0, 0x3c300000),
 *    polled; 16-bit register address, 8-bit data:
 *    write [0x6c, hi, lo, 0x00, data], read [0x6d, hi, lo, 0x00, x]
 *    (the transfer itself as the iOS touch transport does it, see below);
 *  - the clock gate of I2S0 (CLKCON +0x4c bit 7), MCLK (CLKCON +0x0c) and
 *    the I2S pins 7 and 20 are turned on, then iOS's headphone sequence is
 *    written to the codec (with a lower volume, below);
 *  - I2S0 (0x3ca00000) sends 16-bit stereo at 44.1 or 48 kHz; DMA engine 1
 *    (0x38200000, a PL080-like engine) channel 2 feeds its TX FIFO
 *    (+0x10, request line 10) from a ring of descriptors that point at
 *    each other;
 *  - like iOS, no interrupt: a 10 ms timer reads the channel's source
 *    address to know how far playback is.
 * The headphone microphone, the remote buttons and recording are left out.
 *
 * Ear safety: the volume starts at -36 dB and cannot go above max_db
 * (default -20 dB, the level iOS starts at; nano7_audio.max_db=N on the
 * kernel command line, -76..0). Muted when nothing plays.
 */
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>
#include <sound/core.h>
#include <sound/control.h>
#include <sound/initval.h>
#include <sound/pcm.h>
#include <sound/tlv.h>

#define I2S0_PHYS		0x3ca00000u
#define I2S0_TX_FIFO		(I2S0_PHYS + 0x10u)
#define DMA1_CH2		0x140u		/* 0x100 + 0x20 * 2 */
#define DMA_CFG_16BIT_TX	0x84249000u	/* source increment, 16-bit */
#define DMA_GO_I2S0_TX		0x8a81u		/* run, mem->periph, request 10 */
#define DMA_ACK			0x08u

#define REG_HP_L		0x0227u
#define REG_HP_R		0x0228u
#define REG_MUTE		0x0220u		/* bit 5 */

#define VOL_MIN_DB		-76
#define VOL_START_DB		-36
#define POLL_MS			10
#define MAX_PERIODS		16

#undef MODULE_PARAM_PREFIX
#define MODULE_PARAM_PREFIX "nano7_audio."

static int max_db = -20;
module_param(max_db, int, 0444);
MODULE_PARM_DESC(max_db, "highest headphone level in dB (-76..0, default -20)");

struct n7_desc {			/* in memory: as the iOS driver's N31DmaLLI */
	u32 src, dst, next, cfg, count;
};

struct n7_audio {
	struct device *dev;
	void __iomem *spi, *i2s, *dma, *clk, *gpio;
	struct mutex codec_lock;
	bool codec_ok;
	int vol_db, muted_user;
	struct snd_card *card;
	struct snd_pcm_substream *ss;
	struct n7_desc *desc;
	dma_addr_t desc_dma;
	struct hrtimer timer;
	spinlock_t lock;
	bool running;
	unsigned int periods, period_bytes, last_period;
	u32 buf_phys, buf_bytes;
	struct work_struct mute_work;
	bool want_mute;
	unsigned long xfers, errors;
};

/* ---- codec on SPI0 (as spi0_xfer in the iOS driver) ---- */
static u32 rd(void __iomem *b, u32 o) { return readl(b + o); }
static void wr(void __iomem *b, u32 o, u32 v) { writel(v, b + o); }

static bool spi_wait(struct n7_audio *a, u32 mask, u32 want)
{
	ktime_t end = ktime_add_us(ktime_get(), 1000);

	while ((rd(a->spi, 0x08) & mask) != want)
		if (ktime_after(ktime_get(), end))
			return false;
	return true;
}

/*
 * One full-duplex transfer, done the way the iOS touch transport drives the
 * same kind of serial port (n31_touch_transport.c n31_spi_xfer, which also
 * matches RetailOS's routine): lengths in +0x34/+0x4c, START (+0x04 bit 8),
 * then TX bytes in and RX bytes out by FIFO level. The iOS audio driver's
 * own spi0_xfer never sets START; in NanoEmu the codec then never answers.
 */
static bool spi_xfer(struct n7_audio *a, const u8 *tx, u8 *rx, unsigned int n)
{
	unsigned int ti = 0, ri = 0;
	ktime_t end;
	bool ok = false;

	wr(a->spi, 0x0c, rd(a->spi, 0x0c) & ~2u);		/* CS low */
	udelay(2);
	wr(a->spi, 0x04, rd(a->spi, 0x04) & ~0x160u);		/* polled, no START */
	wr(a->spi, 0x00, rd(a->spi, 0x00) | 0x0cu);		/* flush FIFOs */
	if (!spi_wait(a, 0xffc0u, 0))
		goto out;
	wr(a->spi, 0x04, rd(a->spi, 0x04) & ~1u);		/* TX + RX */
	wr(a->spi, 0x08, 0x004000ffu);				/* clear status */
	wr(a->spi, 0x34, n);
	wr(a->spi, 0x4c, n);
	wr(a->spi, 0x04, rd(a->spi, 0x04) | 0x100u);		/* START */
	end = ktime_add_us(ktime_get(), 10000);
	while (ti < n || ri < n) {
		u32 st = rd(a->spi, 0x08);

		if (ri < n && ((st >> 11) & 0x1f)) {
			rx[ri++] = rd(a->spi, 0x20) & 0xff;
			continue;
		}
		if (ti < n && ((st >> 6) & 0x1f) < 12) {
			wr(a->spi, 0x10, tx[ti++]);
			continue;
		}
		if (ktime_after(ktime_get(), end))
			goto out;
		cpu_relax();
	}
	ok = true;
out:
	udelay(2);
	wr(a->spi, 0x04, rd(a->spi, 0x04) & ~0x101u);
	wr(a->spi, 0x0c, rd(a->spi, 0x0c) | 2u);		/* CS high */
	a->xfers++;
	if (!ok)
		a->errors++;
	return ok;
}

static int codec_read(struct n7_audio *a, u16 reg)
{
	u8 tx[5] = { 0x6d, reg >> 8, reg & 0xff, 0, 0 }, rx[5] = { 0 };

	return spi_xfer(a, tx, rx, 5) ? rx[4] : -EIO;
}

static int codec_write(struct n7_audio *a, u16 reg, u8 val)
{
	u8 tx[5] = { 0x6c, reg >> 8, reg & 0xff, 0, val }, rx[5];

	return spi_xfer(a, tx, rx, 5) ? 0 : -EIO;
}

static int codec_rmw(struct n7_audio *a, u16 reg, u8 mask, u8 val)
{
	int old = mask == 0xff ? 0 : codec_read(a, reg);

	if (old < 0)
		return old;
	return codec_write(a, reg, (old & ~mask) | (val & mask));
}

/* dB (<= 0) to the 7-bit gain code, as n31_codec_db_to_reg: 0x40 = mute,
 * 0x4e..0x7f, 0x00 = -50..0 dB (1 dB steps), 0x41..0x4d = -76..-52 dB */
static u8 db_to_reg(int db)
{
	if (db <= -77)
		return 0x40;
	if (db >= 0)
		return 0x00;
	return (db >= -50 ? 128 + db : 78 + (db + 50) / 2) & 0x7f;
}

static int clamp_db(int db)
{
	return clamp(db, VOL_MIN_DB, max_db);
}

/* the only place the headphone level is written: always clamped */
static int codec_set_volume(struct n7_audio *a, int db)
{
	u8 v = db_to_reg(clamp_db(db));
	int r;

	mutex_lock(&a->codec_lock);
	r = codec_write(a, REG_HP_L, v);
	r |= codec_write(a, REG_HP_R, v);
	mutex_unlock(&a->codec_lock);
	return r;
}

static void codec_set_mute(struct n7_audio *a, bool mute)
{
	mutex_lock(&a->codec_lock);
	codec_rmw(a, REG_MUTE, 0x20, mute ? 0x20 : 0);
	mutex_unlock(&a->codec_lock);
}

/* the iOS driver's headphone sequence, reg << 16 | mask << 8 | val; its
 * HP L/R level (0x0227/0x0228) is replaced by the start level here */
static const u32 play_seq[] = {
	0x00074000, 0x02197878, 0x0229ff40, 0x022aff40, 0x00060100,
	0x0201e040, 0xc81fffff, 0xc85fff0f, 0xc96fff0e, 0x0223ff08,
	0x0224ff09, 0x0225ff00, 0x0226ff00, 0x0227ff00, 0x0228ff00,
	0x0229ff41, 0x022aff41, 0x00758080,
};

static void gpio_pin_cmd(struct n7_audio *a, unsigned int p, unsigned int cmd)
{
	u32 bit = 1u << (p & 7), oe = (p >> 3) * 0x20 + 0x14;

	wr(a->gpio, oe, cmd ? rd(a->gpio, oe) | bit : rd(a->gpio, oe) & ~bit);
	wr(a->gpio, 0x1e0, (p >> 3) << 16 | (p & 7) << 8 | cmd);
}

static int hw_init(struct n7_audio *a)
{
	int id0, id1, r2f, i;

	wr(a->dma, DMA1_CH2 + 0x10, 0);			/* stop what may still run */
	wr(a->dma, DMA1_CH2 + 0x30, 0);			/* channel 3 (recording) */
	wr(a->clk, 0x4c, rd(a->clk, 0x4c) & ~BIT(7));	/* I2S0 clock on */
	if (!(rd(a->clk, 0x0c) & 0x80000000u))
		wr(a->clk, 0x0c, 0x80000001u);		/* MCLK on */
	gpio_pin_cmd(a, 7, 3);
	gpio_pin_cmd(a, 20, 3);

	mutex_lock(&a->codec_lock);
	id0 = codec_read(a, 0x0000);
	id1 = codec_read(a, 0x0001);
	r2f = codec_read(a, 0x002f);
	if (id0 < 0 || id1 < 0 || r2f < 0 || r2f == 0xff) {
		mutex_unlock(&a->codec_lock);
		dev_err(a->dev, "codec not answering (%d %d %d)\n", id0, id1, r2f);
		return -ENODEV;
	}
	for (i = 0; i < ARRAY_SIZE(play_seq); i++) {
		u16 reg = play_seq[i] >> 16;
		u8 mask = play_seq[i] >> 8, val = play_seq[i];

		if (reg == REG_HP_L || reg == REG_HP_R)
			val = db_to_reg(clamp_db(VOL_START_DB));
		if (codec_rmw(a, reg, mask, val)) {
			mutex_unlock(&a->codec_lock);
			dev_err(a->dev, "codec set-up failed at step %d\n", i);
			return -EIO;
		}
	}
	codec_rmw(a, REG_MUTE, 0x20, 0x20);		/* muted until playing */
	mutex_unlock(&a->codec_lock);
	dev_info(a->dev, "codec online (r2f 0x%02x), headphones %d dB, at most %d dB\n",
		 r2f, clamp_db(VOL_START_DB), max_db);
	return 0;
}

/* ---- DMA ring (n31_i2s0_start_ring / n31_i2s0_stop_ring) ---- */
static void ring_start(struct n7_audio *a, unsigned int rate)
{
	unsigned int i;

	for (i = 0; i < a->periods; i++) {
		a->desc[i].src = a->buf_phys + i * a->period_bytes;
		a->desc[i].dst = I2S0_TX_FIFO;
		a->desc[i].next = a->desc_dma + ((i + 1) % a->periods) * sizeof(struct n7_desc);
		a->desc[i].cfg = DMA_CFG_16BIT_TX;
		a->desc[i].count = a->period_bytes / 2;
	}
	wmb();
	wr(a->dma, DMA1_CH2 + 0x10, 0);			/* abort channel */
	wr(a->i2s, 0x08, rd(a->i2s, 0x08) & ~6u);	/* TX off */
	wr(a->i2s, 0x00, 1);				/* I2S0 reset */
	wr(a->i2s, 0x04, 0x03100099u);			/* 16-bit stereo TX */
	wr(a->i2s, 0x30, 0x1000u);
	wr(a->i2s, 0x40, rate == 48000 ? 0xfa : 0x110);	/* 48 / 44.1 kHz */
	wr(a->i2s, 0x3c, rd(a->i2s, 0x3c));		/* clear underrun */
	wr(a->dma, DMA_ACK, BIT(2));
	wr(a->dma, DMA1_CH2 + 0x00, a->desc[0].src);
	wr(a->dma, DMA1_CH2 + 0x04, a->desc[0].dst);
	wr(a->dma, DMA1_CH2 + 0x08, a->desc[0].next);
	wr(a->dma, DMA1_CH2 + 0x0c, a->desc[0].cfg);
	wr(a->dma, DMA1_CH2 + 0x14, a->desc[0].count);
	wr(a->dma, DMA1_CH2 + 0x10, DMA_GO_I2S0_TX);
	wr(a->i2s, 0x08, rd(a->i2s, 0x08) | 6u);	/* TX on */
}

static void ring_stop(struct n7_audio *a)
{
	wr(a->dma, DMA1_CH2 + 0x10, 0);
	wr(a->i2s, 0x08, rd(a->i2s, 0x08) & ~6u);
	wr(a->dma, DMA_ACK, BIT(2));
}

static unsigned int ring_pos(struct n7_audio *a)
{
	u32 src = rd(a->dma, DMA1_CH2 + 0x00);

	if (src < a->buf_phys || src >= a->buf_phys + a->buf_bytes)
		return 0;
	return src - a->buf_phys;
}

static enum hrtimer_restart poll_fn(struct hrtimer *t)
{
	struct n7_audio *a = container_of(t, struct n7_audio, timer);
	unsigned int p;
	bool tell = false;

	spin_lock(&a->lock);
	if (a->running) {
		p = ring_pos(a) / a->period_bytes;
		if (p != a->last_period) {
			a->last_period = p;
			tell = true;
		}
	}
	spin_unlock(&a->lock);
	if (tell)
		snd_pcm_period_elapsed(a->ss);
	hrtimer_forward_now(t, ms_to_ktime(POLL_MS));
	return a->running ? HRTIMER_RESTART : HRTIMER_NORESTART;
}

static void mute_work_fn(struct work_struct *w)
{
	struct n7_audio *a = container_of(w, struct n7_audio, mute_work);

	codec_set_mute(a, a->want_mute || a->muted_user);
}

/* ---- ALSA ---- */
static const struct snd_pcm_hardware n7_hw = {
	.info = SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID |
		SNDRV_PCM_INFO_INTERLEAVED | SNDRV_PCM_INFO_BLOCK_TRANSFER,
	.formats = SNDRV_PCM_FMTBIT_S16_LE,
	.rates = SNDRV_PCM_RATE_44100 | SNDRV_PCM_RATE_48000,
	.rate_min = 44100,
	.rate_max = 48000,
	.channels_min = 2,
	.channels_max = 2,
	.buffer_bytes_max = 64 * 1024,
	.period_bytes_min = 1024,
	.period_bytes_max = 16 * 1024,
	.periods_min = 2,
	.periods_max = MAX_PERIODS,
};

static int n7_open(struct snd_pcm_substream *ss)
{
	struct n7_audio *a = snd_pcm_substream_chip(ss);

	ss->runtime->hw = n7_hw;
	a->ss = ss;
	return snd_pcm_hw_constraint_integer(ss->runtime, SNDRV_PCM_HW_PARAM_PERIODS);
}

static int n7_close(struct snd_pcm_substream *ss)
{
	struct n7_audio *a = snd_pcm_substream_chip(ss);

	a->want_mute = true;
	schedule_work(&a->mute_work);
	return 0;
}

static int n7_prepare(struct snd_pcm_substream *ss)
{
	struct n7_audio *a = snd_pcm_substream_chip(ss);
	struct snd_pcm_runtime *rt = ss->runtime;

	a->period_bytes = frames_to_bytes(rt, rt->period_size);
	a->periods = rt->periods;
	a->buf_bytes = a->period_bytes * a->periods;
	a->buf_phys = rt->dma_addr;
	a->last_period = 0;
	a->want_mute = false;
	codec_set_mute(a, a->muted_user);
	return 0;
}

static int n7_trigger(struct snd_pcm_substream *ss, int cmd)
{
	struct n7_audio *a = snd_pcm_substream_chip(ss);

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
		spin_lock(&a->lock);
		ring_start(a, ss->runtime->rate);
		a->last_period = 0;
		a->running = true;
		spin_unlock(&a->lock);
		hrtimer_start(&a->timer, ms_to_ktime(POLL_MS), HRTIMER_MODE_REL);
		return 0;
	case SNDRV_PCM_TRIGGER_STOP:
		spin_lock(&a->lock);
		a->running = false;
		ring_stop(a);
		spin_unlock(&a->lock);
		return 0;
	}
	return -EINVAL;
}

static snd_pcm_uframes_t n7_pointer(struct snd_pcm_substream *ss)
{
	struct n7_audio *a = snd_pcm_substream_chip(ss);

	return bytes_to_frames(ss->runtime, ring_pos(a));
}

static const struct snd_pcm_ops n7_ops = {
	.open = n7_open,
	.close = n7_close,
	.prepare = n7_prepare,
	.trigger = n7_trigger,
	.pointer = n7_pointer,
};

static int vol_info(struct snd_kcontrol *k, struct snd_ctl_elem_info *u)
{
	u->type = SNDRV_CTL_ELEM_TYPE_INTEGER;
	u->count = 1;
	u->value.integer.min = VOL_MIN_DB;
	u->value.integer.max = max_db;
	return 0;
}

static int vol_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct n7_audio *a = snd_kcontrol_chip(k);

	u->value.integer.value[0] = a->vol_db;
	return 0;
}

static int vol_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct n7_audio *a = snd_kcontrol_chip(k);
	int db = clamp_db(u->value.integer.value[0]);

	if (db == a->vol_db)
		return 0;
	a->vol_db = db;
	codec_set_volume(a, db);
	return 1;
}

static const DECLARE_TLV_DB_SCALE(vol_tlv, -7600, 100, 0);

static int mute_get(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct n7_audio *a = snd_kcontrol_chip(k);

	u->value.integer.value[0] = !a->muted_user;
	return 0;
}

static int mute_put(struct snd_kcontrol *k, struct snd_ctl_elem_value *u)
{
	struct n7_audio *a = snd_kcontrol_chip(k);
	int m = !u->value.integer.value[0];

	if (m == a->muted_user)
		return 0;
	a->muted_user = m;
	codec_set_mute(a, a->want_mute || m);
	return 1;
}

static const struct snd_kcontrol_new n7_controls[] = {
	{
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Headphone Playback Volume",
		.access = SNDRV_CTL_ELEM_ACCESS_READWRITE | SNDRV_CTL_ELEM_ACCESS_TLV_READ,
		.info = vol_info, .get = vol_get, .put = vol_put,
		.tlv.p = vol_tlv,
	}, {
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.name = "Headphone Playback Switch",
		.info = snd_ctl_boolean_mono_info, .get = mute_get, .put = mute_put,
	},
};

/* what the codec really holds (for tests and for a check on the iPod) */
static ssize_t codec_level_show(struct device *dev, struct device_attribute *at, char *buf)
{
	struct n7_audio *a = dev_get_drvdata(dev);
	int l, r, m;

	mutex_lock(&a->codec_lock);
	l = codec_read(a, REG_HP_L);
	r = codec_read(a, REG_HP_R);
	m = codec_read(a, REG_MUTE);
	mutex_unlock(&a->codec_lock);
	return sysfs_emit(buf, "left 0x%02x right 0x%02x muted %d level %d dB max %d dB spi %lu errors %lu\n",
			  l & 0xff, r & 0xff, m >= 0 ? !!(m & 0x20) : -1, a->vol_db, max_db,
			  a->xfers, a->errors);
}
static DEVICE_ATTR_RO(codec_level);

static void *map(struct platform_device *pdev, int i)
{
	struct resource *res = platform_get_resource(pdev, IORESOURCE_MEM, i);

	/* CLKCON and GPIO are shared with other drivers: map, don't claim */
	return res ? devm_ioremap(&pdev->dev, res->start, resource_size(res)) : NULL;
}

static int n7_audio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct n7_audio *a;
	struct snd_pcm *pcm;
	int i, r;

	if (max_db > 0)
		max_db = 0;
	if (max_db < VOL_MIN_DB)
		max_db = VOL_MIN_DB;
	a = devm_kzalloc(dev, sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;
	a->dev = dev;
	a->i2s = map(pdev, 0);
	a->spi = map(pdev, 1);
	a->dma = map(pdev, 2);
	a->clk = map(pdev, 3);
	a->gpio = map(pdev, 4);
	if (!a->i2s || !a->spi || !a->dma || !a->clk || !a->gpio)
		return -ENOMEM;
	mutex_init(&a->codec_lock);
	spin_lock_init(&a->lock);
	INIT_WORK(&a->mute_work, mute_work_fn);
	hrtimer_setup(&a->timer, poll_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	platform_set_drvdata(pdev, a);

	r = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (r)
		return r;
	a->desc = dmam_alloc_coherent(dev, MAX_PERIODS * sizeof(struct n7_desc),
				      &a->desc_dma, GFP_KERNEL);
	if (!a->desc)
		return -ENOMEM;

	r = hw_init(a);
	if (r)
		return r;
	a->vol_db = clamp_db(VOL_START_DB);

	r = snd_devm_card_new(dev, SNDRV_DEFAULT_IDX1, "iPodnano", THIS_MODULE, 0, &a->card);
	if (r)
		return r;
	strscpy(a->card->driver, "nano7");
	strscpy(a->card->shortname, "iPod nano headphones");
	strscpy(a->card->longname, "iPod nano 7G headphones (I2S0, codec 0x4281)");
	r = snd_pcm_new(a->card, "nano7", 0, 1, 0, &pcm);
	if (r)
		return r;
	pcm->private_data = a;
	strscpy(pcm->name, "headphones");
	snd_pcm_set_ops(pcm, SNDRV_PCM_STREAM_PLAYBACK, &n7_ops);
	snd_pcm_set_managed_buffer_all(pcm, SNDRV_DMA_TYPE_DEV, dev, 64 * 1024, 64 * 1024);
	for (i = 0; i < ARRAY_SIZE(n7_controls); i++) {
		r = snd_ctl_add(a->card, snd_ctl_new1(&n7_controls[i], a));
		if (r)
			return r;
	}
	r = snd_card_register(a->card);
	if (r)
		return r;
	return device_create_file(dev, &dev_attr_codec_level);
}

static void n7_audio_remove(struct platform_device *pdev)
{
	struct n7_audio *a = platform_get_drvdata(pdev);

	hrtimer_cancel(&a->timer);
	ring_stop(a);
	device_remove_file(&pdev->dev, &dev_attr_codec_level);
}

static const struct of_device_id n7_audio_of[] = {
	{ .compatible = "apple,s5l8740-audio" },
	{ }
};

static struct platform_driver n7_audio_driver = {
	.probe = n7_audio_probe,
	.remove = n7_audio_remove,
	.driver = { .name = "nano7-audio", .of_match_table = n7_audio_of },
};
builtin_platform_driver(n7_audio_driver);
