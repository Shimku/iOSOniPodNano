/* SPDX-License-Identifier: GPL-2.0 */
/*
 * nanosnd.h: the smallest ALSA client that the iPod nano's sound card
 * needs, straight on the kernel's ioctls (no alsa-lib): 16-bit stereo
 * playback on /dev/snd/pcmC0D0p and the "Headphone Playback Volume" /
 * "Headphone Playback Switch" controls on /dev/snd/controlC0.
 * The volume ceiling is enforced in the kernel driver, not here.
 */
#ifndef NANOSND_H
#define NANOSND_H

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sound/asound.h>

#define NSND_PCM "/dev/snd/pcmC0D0p"
#define NSND_CTL "/dev/snd/controlC0"

struct nsnd {
	int fd;
	unsigned int rate, period, buffer;	/* frames */
	unsigned long written, xruns;
};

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
