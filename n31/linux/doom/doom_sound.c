// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Sound for doomgeneric on the iPod nano: sound effects and music through
 * the headphone ALSA card (sound/nanosnd.h).
 *
 *  - Sound effects: the WAD's DMX lumps (8-bit, usually 11025 Hz) are
 *    mixed here, 8 channels, with Doom's own volume and stereo position.
 *  - Music: Chocolate Doom's OPL music player (i_oplmusic.c, MIDI reader
 *    midifile.c, the Nuked OPL3 emulator opl3.c and opl_queue.c; GPL-2.0,
 *    fetched at build time, not kept here) plays the MUS lumps with the
 *    WAD's GENMIDI instruments, as Doom did on an AdLib / Sound Blaster.
 *    This file stands in for Chocolate Doom's opl.c and opl_sdl.c: the
 *    emulated chip is run from the audio thread below.
 *
 * One thread writes 44.1 kHz stereo to the card, period by period; the
 * game thread changes the channel table under a lock.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "doomtype.h"
#include "i_sound.h"
#include "i_system.h"
#include "m_misc.h"
#include "w_wad.h"
#include "z_zone.h"
#include "deh_str.h"

#include "opl.h"
#include "opl3.h"
#include "opl_queue.h"

#include "nanosnd.h"

#define RATE		44100
#define PERIOD		1024
#define PERIODS		4
#define CHANNELS	16

/* settings m_config.c expects when sound is compiled in (SDL ones unused) */
int use_libsamplerate = 0;
float libsamplerate_scale = 0.65f;
char *timidity_cfg_path = "";
char *gus_patch_path = "";
int gus_ram_kb = 1024;

void I_InitTimidityConfig(void) { }

void *I_Realloc(void *ptr, size_t size)
{
	void *p = realloc(ptr, size);

	if (size && !p)
		I_Error("I_Realloc: out of memory (%zu bytes)", size);
	return p;
}

static struct nsnd out;
static pthread_t thread;
static int running;
static pthread_mutex_t mix_lock = PTHREAD_MUTEX_INITIALIZER;
static int use_prefix;

struct chan {
	const uint8_t *data;	/* 8-bit unsigned samples */
	uint32_t len, pos, step;	/* pos/step 16.16 */
	int left, right;	/* 0..255 */
	sfxinfo_t *sfx;
};
static struct chan chans[CHANNELS];

struct sfx_cache {
	uint8_t *data;
	uint32_t len, rate;
};

/* ---- the emulated OPL chip (opl.h, for i_oplmusic.c) ---- */
static opl3_chip chip;
static pthread_mutex_t chip_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t cb_lock = PTHREAD_MUTEX_INITIALIZER;	/* OPL_Lock */
static pthread_mutex_t queue_lock = PTHREAD_MUTEX_INITIALIZER;
static opl_callback_queue_t *queue;
static uint64_t now_us, pause_offset;
static int opl_paused, opl_on;
static unsigned int opl_rate = RATE;

/* timing figures for the log */
static uint64_t opl_ns, mix_ns, periods_done;
static int music_too_slow;

void OPL_SetSampleRate(unsigned int rate) { opl_rate = rate; }

opl_init_result_t OPL_Init(unsigned int port_base)
{
	(void)port_base;
	if (!queue)
		queue = OPL_Queue_Create();
	OPL3_Reset(&chip, opl_rate);
	now_us = pause_offset = 0;
	opl_paused = 0;
	opl_on = 1;
	return OPL_INIT_OPL3;
}

void OPL_Shutdown(void)
{
	pthread_mutex_lock(&queue_lock);
	opl_on = 0;
	if (queue)
		OPL_Queue_Clear(queue);
	pthread_mutex_unlock(&queue_lock);
}

void OPL_WriteRegister(int reg, int value)
{
	if (reg == OPL_REG_TIMER1 || reg == OPL_REG_TIMER2 || reg == OPL_REG_TIMER_CTRL)
		return;		/* no timers: music is timed by the callbacks */
	pthread_mutex_lock(&chip_lock);
	OPL3_WriteRegBuffered(&chip, (Bit16u)reg, (Bit8u)value);
	pthread_mutex_unlock(&chip_lock);
}

static int port_reg;
void OPL_WritePort(opl_port_t port, unsigned int value)
{
	if (port == OPL_REGISTER_PORT)
		port_reg = value;
	else if (port == OPL_REGISTER_PORT_OPL3)
		port_reg = value | 0x100;
	else
		OPL_WriteRegister(port_reg, value);
}

unsigned int OPL_ReadPort(opl_port_t port) { (void)port; return 0; }
unsigned int OPL_ReadStatus(void) { return 0; }
opl_init_result_t OPL_Detect(void) { return OPL_INIT_OPL3; }

/* the register set-up Doom's own sound library does */
void OPL_InitRegisters(int opl3)
{
	int bank, r;

	for (bank = 0; bank <= (opl3 ? 0x100 : 0); bank += 0x100) {
		if (bank)
			OPL_WriteRegister(OPL_REG_NEW, 0x01);
		for (r = OPL_REGS_LEVEL; r <= OPL_REGS_LEVEL + OPL_NUM_OPERATORS; r++)
			OPL_WriteRegister(bank | r, 0x3f);
		for (r = OPL_REGS_ATTACK; r <= OPL_REGS_WAVEFORM + OPL_NUM_OPERATORS; r++)
			OPL_WriteRegister(bank | r, 0x00);
		for (r = 1; r < OPL_REGS_LEVEL; r++)
			OPL_WriteRegister(bank | r, 0x00);
	}
	OPL_WriteRegister(OPL_REG_WAVEFORM_ENABLE, 0x20);
	if (opl3)
		OPL_WriteRegister(OPL_REG_NEW, 0x01);
	OPL_WriteRegister(OPL_REG_FM_MODE, 0x40);
}

void OPL_SetCallback(uint64_t us, opl_callback_t callback, void *data)
{
	pthread_mutex_lock(&queue_lock);
	OPL_Queue_Push(queue, callback, data, now_us - pause_offset + us);
	pthread_mutex_unlock(&queue_lock);
}

void OPL_ClearCallbacks(void)
{
	pthread_mutex_lock(&queue_lock);
	OPL_Queue_Clear(queue);
	pthread_mutex_unlock(&queue_lock);
}

void OPL_AdjustCallbacks(float factor)
{
	pthread_mutex_lock(&queue_lock);
	OPL_Queue_AdjustCallbacks(queue, now_us, factor);
	pthread_mutex_unlock(&queue_lock);
}

void OPL_Lock(void) { pthread_mutex_lock(&cb_lock); }
void OPL_Unlock(void) { pthread_mutex_unlock(&cb_lock); }
void OPL_Delay(uint64_t us) { usleep(us); }

void OPL_SetPaused(int paused)
{
	pthread_mutex_lock(&queue_lock);
	opl_paused = paused;
	pthread_mutex_unlock(&queue_lock);
}

/* run due callbacks (they write registers and schedule the next ones) */
static void opl_advance(unsigned int frames)
{
	opl_callback_t cb;
	void *data;
	uint64_t us = (uint64_t)frames * OPL_SECOND / opl_rate;

	pthread_mutex_lock(&queue_lock);
	now_us += us;
	if (opl_paused)
		pause_offset += us;
	while (opl_on && !OPL_Queue_IsEmpty(queue) &&
	       now_us >= OPL_Queue_Peek(queue) + pause_offset) {
		if (!OPL_Queue_Pop(queue, &cb, &data))
			break;
		pthread_mutex_unlock(&queue_lock);
		pthread_mutex_lock(&cb_lock);
		cb(data);
		pthread_mutex_unlock(&cb_lock);
		pthread_mutex_lock(&queue_lock);
	}
	pthread_mutex_unlock(&queue_lock);
}

/* frames of music into buf (interleaved stereo), split at callback times */
static void opl_fill(int16_t *buf, unsigned int frames)
{
	while (frames) {
		unsigned int n = frames;

		pthread_mutex_lock(&queue_lock);
		if (opl_on && !opl_paused && !OPL_Queue_IsEmpty(queue)) {
			uint64_t due = OPL_Queue_Peek(queue) + pause_offset;
			uint64_t left = due > now_us ? due - now_us : 0;
			uint64_t k = left * opl_rate / OPL_SECOND;

			if (k < n)
				n = k ? k : 1;
		}
		pthread_mutex_unlock(&queue_lock);
		pthread_mutex_lock(&chip_lock);
		OPL3_GenerateStream(&chip, buf, n);
		pthread_mutex_unlock(&chip_lock);
		opl_advance(n);
		buf += 2 * n;
		frames -= n;
	}
}

/* ---- mixing thread ---- */
static uint64_t ns_now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec;
}

static void *mixer(void *arg)
{
	static int16_t music[PERIOD * 2], outbuf[PERIOD * 2];
	static int32_t acc[PERIOD * 2];
	int32_t dc[2] = { 0, 0 };
	uint64_t slow_ns = 0;
	unsigned int i, c;

	(void)arg;
	while (running) {
		uint64_t t0 = ns_now(), t1;

		memset(acc, 0, sizeof(acc));
		if (opl_on && !music_too_slow) {
			opl_fill(music, PERIOD);
			/* the OPL's half-sine waves carry a DC offset that a sound
			 * card's output capacitor removed: a gentle high-pass */
			for (i = 0; i < PERIOD * 2; i++) {
				int32_t *d = &dc[i & 1];

				*d += (music[i] * 256 - *d) / 1024;
				acc[i] = music[i] - (*d >> 8);
			}
		}
		t1 = ns_now();
		pthread_mutex_lock(&mix_lock);
		for (c = 0; c < CHANNELS; c++) {
			struct chan *ch = &chans[c];

			if (!ch->data)
				continue;
			for (i = 0; i < PERIOD; i++) {
				uint32_t p = ch->pos >> 16;
				int s;

				if (p >= ch->len) {
					ch->data = NULL;
					break;
				}
				s = (ch->data[p] - 128) << 8;
				acc[2 * i] += s * ch->left >> 8;
				acc[2 * i + 1] += s * ch->right >> 8;
				ch->pos += ch->step;
			}
		}
		pthread_mutex_unlock(&mix_lock);
		for (i = 0; i < PERIOD * 2; i++)
			outbuf[i] = acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i];
		opl_ns += t1 - t0;
		mix_ns += ns_now() - t1;
		periods_done++;
		/* if the music alone needs most of the time, the game would
		 * stutter: keep the effects, stop the music (checked every 4 s) */
		slow_ns += t1 - t0;
		if (periods_done % 172 == 0) {
			if (!music_too_slow && slow_ns > 172ull * PERIOD * 1000000000ull / RATE * 6 / 10) {
				music_too_slow = 1;
				printf("doom: music turned off, the iPod is too slow for it here "
				       "(%.1f ms of each %.1f ms)\n", slow_ns / 1e6 / 172,
				       PERIOD * 1000.0 / RATE);
			}
			slow_ns = 0;
		}
		if (nsnd_write(&out, outbuf, PERIOD) < 0)
			break;
	}
	return NULL;
}

static int start_output(void)
{
	int r;

	if (running)
		return 1;
	r = nsnd_open(&out, RATE, PERIOD, PERIODS);
	if (r < 0) {
		printf("doom: no sound (%s)\n", strerror(-r));
		return 0;
	}
	running = 1;
	if (pthread_create(&thread, NULL, mixer, NULL)) {
		running = 0;
		nsnd_close(&out, 0);
		return 0;
	}
	printf("doom: sound on, %u Hz, %u frames x %u\n", out.rate, out.period, PERIODS);
	return 1;
}

/* timing line (also called from doom_nano7.c when doom is stopped by a signal) */
void doom_sound_stats(void)
{
	char line[256];
	int n;

	if (!periods_done)
		return;
	n = snprintf(line, sizeof(line), "doom: sound ran %.1f s; per %u-frame period (%.1f ms): "
		     "music %.2f ms, effects %.2f ms; %lu underruns\n",
		     periods_done * (double)PERIOD / RATE, PERIOD, PERIOD * 1000.0 / RATE,
		     opl_ns / 1e6 / periods_done, mix_ns / 1e6 / periods_done, out.xruns);
	if (n > 0 && write(1, line, n) < 0)
		return;
}

static void stop_output(void)
{
	if (!running)
		return;
	running = 0;
	pthread_join(thread, NULL);
	nsnd_close(&out, 0);
	doom_sound_stats();
	periods_done = 0;
}

/* ---- sound effects module ---- */
static boolean snd_init(boolean prefix)
{
	use_prefix = prefix;
	memset(chans, 0, sizeof(chans));
	return start_output();
}

static void snd_shutdown(void)
{
	stop_output();
}

static int snd_lump(sfxinfo_t *sfx)
{
	char name[16];

	if (sfx->link)
		sfx = sfx->link;
	if (use_prefix)
		M_snprintf(name, sizeof(name), "ds%s", DEH_String(sfx->name));
	else
		M_StringCopy(name, DEH_String(sfx->name), sizeof(name));
	return W_GetNumForName(name);
}

/* DMX sound lump: format 3, rate, length, 16 pad bytes, samples, 16 pad */
static struct sfx_cache *snd_load(sfxinfo_t *sfx)
{
	struct sfx_cache *c = sfx->driver_data;
	const uint8_t *d;
	uint32_t lumplen, len;
	int lump;

	if (c)
		return c->data ? c : NULL;
	c = Z_Malloc(sizeof(*c), PU_STATIC, NULL);
	memset(c, 0, sizeof(*c));
	sfx->driver_data = c;
	lump = sfx->lumpnum;
	if (lump < 0 || lump >= (int)numlumps)
		return NULL;
	lumplen = W_LumpLength(lump);
	d = W_CacheLumpNum(lump, PU_STATIC);
	if (lumplen < 8 || d[0] != 3 || d[1] != 0)
		return NULL;
	len = d[4] | d[5] << 8 | d[6] << 16 | (uint32_t)d[7] << 24;
	if (len > lumplen - 8 || len <= 48)
		return NULL;
	c->rate = d[2] | d[3] << 8;
	c->data = (uint8_t *)d + 8 + 16;
	c->len = len - 32;
	if (!c->rate)
		c->data = NULL;
	return c->data ? c : NULL;
}

static void set_params(struct chan *ch, int vol, int sep)
{
	/* as Chocolate Doom: left = (254 - sep) * vol / 127 */
	if (vol < 0)
		vol = 0;
	if (vol > 127)
		vol = 127;
	if (sep < 0)
		sep = 0;
	if (sep > 254)
		sep = 254;
	ch->left = (254 - sep) * vol / 127;
	ch->right = sep * vol / 127;
}

static void snd_params(int channel, int vol, int sep)
{
	if (channel < 0 || channel >= CHANNELS)
		return;
	pthread_mutex_lock(&mix_lock);
	set_params(&chans[channel], vol, sep);
	pthread_mutex_unlock(&mix_lock);
}

static int snd_start(sfxinfo_t *sfx, int channel, int vol, int sep)
{
	struct sfx_cache *c;
	struct chan *ch;

	if (channel < 0 || channel >= CHANNELS)
		return -1;
	c = snd_load(sfx);
	if (!c)
		return -1;
	pthread_mutex_lock(&mix_lock);
	ch = &chans[channel];
	ch->data = c->data;
	ch->len = c->len;
	ch->pos = 0;
	ch->step = (uint32_t)(((uint64_t)c->rate << 16) / RATE);
	ch->sfx = sfx;
	set_params(ch, vol, sep);
	pthread_mutex_unlock(&mix_lock);
	return channel;
}

static void snd_stop(int channel)
{
	if (channel < 0 || channel >= CHANNELS)
		return;
	pthread_mutex_lock(&mix_lock);
	chans[channel].data = NULL;
	pthread_mutex_unlock(&mix_lock);
}

static boolean snd_playing(int channel)
{
	boolean r;

	if (channel < 0 || channel >= CHANNELS)
		return false;
	pthread_mutex_lock(&mix_lock);
	r = chans[channel].data != NULL;
	pthread_mutex_unlock(&mix_lock);
	return r;
}

static void snd_update(void) { }

static void snd_cache(sfxinfo_t *sounds, int n)
{
	(void)sounds;
	(void)n;	/* loaded on first use; the WAD is already in memory */
}

static snddevice_t snd_devices[] = { SNDDEVICE_SB, SNDDEVICE_PAS, SNDDEVICE_GUS,
				     SNDDEVICE_WAVEBLASTER, SNDDEVICE_SOUNDCANVAS,
				     SNDDEVICE_AWE32 };

sound_module_t DG_sound_module = {
	snd_devices, sizeof(snd_devices) / sizeof(snd_devices[0]),
	snd_init, snd_shutdown, snd_lump, snd_update, snd_params,
	snd_start, snd_stop, snd_playing, snd_cache,
};

/* ---- music: Chocolate Doom's OPL player, started with the output ---- */
extern const music_module_t choc_music_opl_module;
music_module_t DG_music_module;

static boolean mus_init(void)
{
	if (!start_output())
		return false;
	return choc_music_opl_module.Init();
}

static void mus_shutdown(void)
{
	choc_music_opl_module.Shutdown();
	stop_output();
}

__attribute__((constructor)) static void mus_setup(void)
{
	DG_music_module = choc_music_opl_module;
	DG_music_module.Init = mus_init;
	DG_music_module.Shutdown = mus_shutdown;
}
