/* SPDX-License-Identifier: GPL-2.0 */
/*
 * nanosnd.h: the smallest ALSA client that the iPod nano's sound card
 * needs, straight on the kernel's ioctls (no alsa-lib): 16-bit stereo
 * playback on /dev/snd/pcmC0D0p and the "Headphone Playback Volume" /
 * "Headphone Playback Switch" controls on /dev/snd/controlC0.
 * The volume ceiling is enforced in the kernel driver, not here.
 *
 * Bluetooth: while headphones are connected ("bt", the Settings tile), the
 * file NSND_BT_ROUTE exists and the sound goes to the FIFO NSND_BT_FIFO
 * instead, as 16-bit stereo 44100 Hz (48000 Hz is converted here); btpcm
 * applies the wired volume there, with the same -20 dB ceiling.
 */
#ifndef NANOSND_H
#define NANOSND_H

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sound/asound.h>

#define NSND_PCM "/dev/snd/pcmC0D0p"
#define NSND_CTL "/dev/snd/controlC0"
#define NSND_BT_ROUTE "/tmp/bt/route"
#define NSND_BT_FIFO "/tmp/bt/pcm"

struct nsnd {
	int fd;
	unsigned int rate, period, buffer;	/* frames */
	unsigned long written, xruns;
	int bt;				/* 1: to the Bluetooth FIFO */
	uint32_t bt_pos;		/* 48000 -> 44100: 16.16 position */
	int16_t bt_last[2];
};

/* the Bluetooth route, if headphones are connected and btpcm reads */
static __attribute__((unused)) int nsnd_open_bt(struct nsnd *s, unsigned int rate, unsigned int period,
			unsigned int periods)
{
	int fd;

	if (access(NSND_BT_ROUTE, F_OK))
		return -1;
	fd = open(NSND_BT_FIFO, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return -1;
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
	signal(SIGPIPE, SIG_IGN);
	s->fd = fd;
	s->bt = 1;
	s->rate = rate;
	s->period = period;
	s->buffer = period * periods;
	return 0;
}

static __attribute__((unused)) int nsnd_bt_out(struct nsnd *s, const int16_t *buf, size_t bytes)
{
	while (bytes) {
		ssize_t w = write(s->fd, buf, bytes);

		if (w < 0) {
			if (errno == EINTR)
				continue;
			return -errno;
		}
		buf += w / 2;
		bytes -= w;
	}
	return 0;
}

/* 48000 Hz to 44100 Hz, linear, for the Bluetooth route */
static __attribute__((unused)) int nsnd_bt_write48(struct nsnd *s, const int16_t *in, unsigned int n)
{
	static const uint32_t step = (uint32_t)((48000ull << 16) / 44100);
	int16_t out[512];
	unsigned int k = 0;
	int r;

	while (n) {
		uint32_t i = s->bt_pos >> 16, f = s->bt_pos & 0xffff;
		const int16_t *a, *b;
		int c;

		if (i >= 1) {
			/* consume whole input frames up to the position */
			unsigned int used = i < n ? i : n;

			s->bt_last[0] = in[2 * (used - 1)];
			s->bt_last[1] = in[2 * (used - 1) + 1];
			in += 2 * used;
			n -= used;
			s->bt_pos -= used << 16;
			continue;
		}
		a = s->bt_last;
		b = in;
		for (c = 0; c < 2; c++)
			out[k++] = (int16_t)(a[c] + (((int32_t)(b[c] - a[c]) * (int32_t)f) >> 16));
		s->bt_pos += step;
		if (k == 512) {
			if ((r = nsnd_bt_out(s, out, sizeof(out))) < 0)
				return r;
			k = 0;
		}
	}
	return k ? nsnd_bt_out(s, out, k * 2) : 0;
}

static void nsnd_mask_set(struct snd_pcm_hw_params *p, int n, unsigned int bit)
{
	struct snd_mask *m = &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];

	memset(m, 0, sizeof(*m));
	m->bits[bit >> 5] = 1u << (bit & 31);
}

static struct snd_interval *nsnd_iv(struct snd_pcm_hw_params *p, int n)
{
	return &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
}

static void nsnd_iv_set(struct snd_pcm_hw_params *p, int n, unsigned int v)
{
	struct snd_interval *i = nsnd_iv(p, n);

	memset(i, 0, sizeof(*i));
	i->min = i->max = v;
	i->integer = 1;
}

/* 0 on success, -errno on failure (rate must be 44100 or 48000) */
static __attribute__((unused)) int nsnd_open(struct nsnd *s, unsigned int rate, unsigned int period,
		     unsigned int periods)
{
	struct snd_pcm_hw_params hw;
	struct snd_pcm_sw_params sw;
	unsigned int i, bound;

	memset(s, 0, sizeof(*s));
	if (!nsnd_open_bt(s, rate, period, periods))
		return 0;
	s->fd = open(NSND_PCM, O_WRONLY | O_CLOEXEC);
	if (s->fd < 0)
		return -errno;
	memset(&hw, 0, sizeof(hw));
	for (i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_MASK - SNDRV_PCM_HW_PARAM_FIRST_MASK; i++)
		memset(&hw.masks[i], 0xff, sizeof(hw.masks[i]));
	for (i = 0; i <= SNDRV_PCM_HW_PARAM_LAST_INTERVAL - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL; i++)
		hw.intervals[i].max = UINT_MAX;
	hw.rmask = ~0u;
	nsnd_mask_set(&hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	nsnd_mask_set(&hw, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
	nsnd_mask_set(&hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	nsnd_iv_set(&hw, SNDRV_PCM_HW_PARAM_SAMPLE_BITS, 16);
	nsnd_iv_set(&hw, SNDRV_PCM_HW_PARAM_FRAME_BITS, 32);
	nsnd_iv_set(&hw, SNDRV_PCM_HW_PARAM_CHANNELS, 2);
	nsnd_iv_set(&hw, SNDRV_PCM_HW_PARAM_RATE, rate);
	nsnd_iv_set(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, period);
	nsnd_iv_set(&hw, SNDRV_PCM_HW_PARAM_PERIODS, periods);
	if (ioctl(s->fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) < 0)
		goto fail;
	s->rate = rate;
	s->period = nsnd_iv(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE)->min;
	s->buffer = nsnd_iv(&hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE)->min;

	memset(&sw, 0, sizeof(sw));
	sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw.period_step = 1;
	sw.avail_min = s->period;
	sw.start_threshold = s->period * 2 < s->buffer ? s->period * 2 : s->buffer;
	sw.stop_threshold = s->buffer;
	for (bound = s->buffer; bound * 2 <= INT_MAX - s->buffer; bound *= 2)
		;
	sw.boundary = bound;
	if (ioctl(s->fd, SNDRV_PCM_IOCTL_SW_PARAMS, &sw) < 0 ||
	    ioctl(s->fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
		goto fail;
	return 0;
fail:
	i = errno;
	close(s->fd);
	s->fd = -1;
	return -(int)i;
}

/* writes n frames (stereo pairs); restarts after an underrun */
static __attribute__((unused)) int nsnd_write(struct nsnd *s, const int16_t *buf, unsigned int n)
{
	if (s->bt) {
		int r = s->rate == 48000 ? nsnd_bt_write48(s, buf, n) : nsnd_bt_out(s, buf, (size_t)n * 4);

		if (!r)
			s->written += n;
		return r;
	}
	while (n) {
		struct snd_xferi x = { .buf = (void *)buf, .frames = n };

		if (ioctl(s->fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EPIPE) {
				s->xruns++;
				if (ioctl(s->fd, SNDRV_PCM_IOCTL_PREPARE) < 0)
					return -errno;
				continue;
			}
			return -errno;
		}
		buf += 2 * x.result;
		n -= x.result;
		s->written += x.result;
	}
	return 0;
}

static __attribute__((unused)) void nsnd_close(struct nsnd *s, int drain)
{
	if (s->fd < 0)
		return;
	if (s->bt) {
		close(s->fd);
		s->fd = -1;
		return;
	}
	if (drain)
		ioctl(s->fd, SNDRV_PCM_IOCTL_DRAIN);
	else
		ioctl(s->fd, SNDRV_PCM_IOCTL_DROP);
	close(s->fd);
	s->fd = -1;
}

/* ---- controls ---- */
static __attribute__((unused)) int nsnd_ctl(const char *name, int write, long *val, long *min, long *max)
{
	struct snd_ctl_elem_info info;
	struct snd_ctl_elem_value v;
	int fd = open(NSND_CTL, O_RDWR | O_CLOEXEC), r = 0;

	if (fd < 0)
		return -errno;
	memset(&info, 0, sizeof(info));
	info.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
	strncpy((char *)info.id.name, name, sizeof(info.id.name) - 1);
	if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0) {
		r = -errno;
		goto out;
	}
	if (min)
		*min = info.type == SNDRV_CTL_ELEM_TYPE_INTEGER ? info.value.integer.min : 0;
	if (max)
		*max = info.type == SNDRV_CTL_ELEM_TYPE_INTEGER ? info.value.integer.max : 1;
	memset(&v, 0, sizeof(v));
	v.id = info.id;
	if (write) {
		v.value.integer.value[0] = *val;
		if (ioctl(fd, SNDRV_CTL_IOCTL_ELEM_WRITE, &v) < 0)
			r = -errno;
	}
	if (!r && ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &v) < 0)
		r = -errno;
	if (!r)
		*val = v.value.integer.value[0];
out:
	close(fd);
	return r;
}

#define NSND_VOLUME "Headphone Playback Volume"
#define NSND_SWITCH "Headphone Playback Switch"

#endif
