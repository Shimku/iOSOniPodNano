// SPDX-License-Identifier: GPL-3.0-or-later
/* ScummVM's sound out of the iPod (wired, or Bluetooth headphones when
 * connected) through sound/nanosnd.h, for the C++ backend
 * (nano7_backend.cpp). 16-bit stereo at 44100 Hz. */
#include <stdio.h>
#include <string.h>

#include "nanosnd.h"

static struct nsnd out;
static int open_ok;

int n7snd_open(void)
{
	int r = nsnd_open(&out, 44100, 1024, 4);

	open_ok = r >= 0;
	return r;
}

int n7snd_bt(void)
{
	return open_ok && out.bt;
}

int n7snd_write(const int16_t *buf, unsigned frames)
{
	if (!open_ok && n7snd_open() < 0)
		return -1;
	if (nsnd_write(&out, buf, frames) < 0) {
		/* Bluetooth headphones went away: back to the wired card */
		nsnd_close(&out, 0);
		open_ok = 0;
		return n7snd_open() < 0 ? -1 : 0;
	}
	return 0;
}

void n7snd_close(void)
{
	if (!open_ok)
		return;
	nsnd_close(&out, 0);
	open_ok = 0;
	printf("scummvm: sound off (%lu frames played, %lu underruns)\n", out.written, out.xruns);
}
