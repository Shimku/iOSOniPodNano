// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Quake's sound on the iPod: id's mixer (snd_dma.c, snd_mix.c, snd_mem.c)
 * paints 16-bit stereo at 22050 Hz into a ring buffer; a thread here plays
 * it through the iPod's sound card with sound/nanosnd.h (or to Bluetooth
 * headphones, when connected), doubled to 44100 Hz. The volume ceiling is
 * in the kernel driver (wired) and in btpcm (Bluetooth), as for every
 * program. The played part of the ring is cleared, so a pause in the game
 * (loading a map) is silence rather than a repeating sound.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quakedef.h"
#include "nanosnd.h"

#define RATE_IN 22050
#define RING (1 << 14)		/* frames in the ring, 0.74 s */
#define PERIOD 512		/* frames at 22050 per write */

volatile dma_t sn;	/* declared in sound.h */
static int16_t ring_buf[RING * 2];
static volatile unsigned rpos;	/* frames played (mod RING) */
static volatile int running;
static pthread_t thread;
static struct nsnd out;

static void *player(void *arg)
{
	static int16_t buf[PERIOD * 4];

	(void)arg;
	while (running) {
		unsigned p = rpos;

		for (unsigned i = 0; i < PERIOD; i++) {
			int16_t *s = &ring_buf[((p + i) & (RING - 1)) * 2];
			int16_t *n = &ring_buf[((p + i + 1) & (RING - 1)) * 2];

			buf[4 * i] = s[0];
			buf[4 * i + 1] = s[1];
			buf[4 * i + 2] = (int16_t)((s[0] + n[0]) / 2);
			buf[4 * i + 3] = (int16_t)((s[1] + n[1]) / 2);
		}
		for (unsigned i = 0; i < PERIOD; i++)
			memset(&ring_buf[((p + i) & (RING - 1)) * 2], 0, 4);
		rpos = (p + PERIOD) & (RING - 1);
		if (nsnd_write(&out, buf, PERIOD * 2) < 0) {
			/* Bluetooth headphones went away: back to the wired card */
			nsnd_close(&out, 0);
			if (nsnd_open(&out, 44100, 1024, 4) < 0)
				break;
		}
	}
	return NULL;
}

qboolean SNDDMA_Init(void)
{
	int r = nsnd_open(&out, 44100, 1024, 4);

	if (r < 0) {
		printf("quake: no sound (%s)\n", strerror(-r));
		return false;
	}
	memset((void *)&sn, 0, sizeof(sn));
	sn.splitbuffer = 0;
	sn.samplebits = 16;
	sn.speed = RATE_IN;
	sn.channels = 2;
	sn.samples = RING * 2;
	sn.samplepos = 0;
	sn.submission_chunk = 1;
	sn.buffer = (unsigned char *)ring_buf;
	sn.soundalive = sn.gamealive = true;
	shm = &sn;
	running = 1;
	if (pthread_create(&thread, NULL, player, NULL)) {
		running = 0;
		nsnd_close(&out, 0);
		return false;
	}
	printf("quake: sound on (%s, 22050 Hz played at 44100 Hz)\n", out.bt ? "Bluetooth" : "wired");
	return true;
}

int SNDDMA_GetDMAPos(void)
{
	shm->samplepos = (int)(rpos * 2);
	return shm->samplepos;
}

void SNDDMA_Shutdown(void)
{
	if (!running)
		return;
	running = 0;
	pthread_join(thread, NULL);
	nsnd_close(&out, 0);
	printf("quake: sound off (%lu frames played, %lu underruns)\n", out.written, out.xruns);
}

void SNDDMA_Submit(void)
{
}
