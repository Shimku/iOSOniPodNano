// SPDX-License-Identifier: GPL-2.0
/*
 * btpcm: carries the apps' sound to the Bluetooth headphones.
 * Reads 16-bit stereo 44100 Hz samples from the FIFO /tmp/bt/pcm (written
 * by sound/nanosnd.h while headphones are connected), applies the same
 * volume as the wired headphones, never more than -20 dB (the ear-safety
 * ceiling: the level iOS starts at and the wired driver's default most),
 * and writes the result to stdout, which "bt" pipes into
 * "bluealsa-cli open" for the headphones' A2DP stream.
 * The volume comes from the audio driver's codec_level ("level N dB max M
 * dB") and the mute from the "Headphone Playback Switch" control (the
 * codec itself is muted whenever the wired output is idle, as it is while
 * the sound goes here), both read four times a second.
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "nanosnd.h"

#define FIFO "/tmp/bt/pcm"
#define LEVEL "/sys/bus/platform/devices/3ca00000.audio/codec_level"
#define CEILING_DB (-20)
#define FLOOR_DB (-76)

static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

/* the gain as a 1.15 fixed-point factor; 0 when muted or unknown */
static int32_t read_gain(int *db_out)
{
	char buf[256];
	int fd = open(LEVEL, O_RDONLY | O_CLOEXEC), n, db = FLOOR_DB, max = CEILING_DB, muted = 1;
	const char *p;
	long on = 0;

	if (fd >= 0) {
		n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n > 0) {
			buf[n] = 0;
			if ((p = strstr(buf, "level ")))
				db = atoi(p + 6);
			if ((p = strstr(buf, "max ")))
				max = atoi(p + 4);
		}
	}
	if (nsnd_ctl(NSND_SWITCH, 0, &on, NULL, NULL) == 0)
		muted = !on;
	if (db > max)
		db = max;
	if (db > CEILING_DB)
		db = CEILING_DB;
	if (db < FLOOR_DB)
		db = FLOOR_DB;
	*db_out = muted ? -999 : db;
	return muted ? 0 : (int32_t)(32768.0 * pow(10.0, db / 20.0) + 0.5);
}

int main(int argc, char **argv)
{
	static int16_t buf[4096];
	int fd, gdb = -999, last = 1000, quiet = argc > 1 && !strcmp(argv[1], "-q");
	int32_t gain = 0;
	double next = 0;

	mkdir("/tmp/bt", 0755);
	if (mkfifo(FIFO, 0666) < 0 && errno != EEXIST) {
		perror("btpcm: " FIFO);
		return 1;
	}
	/* read and write: the FIFO never reports end-of-file between apps */
	fd = open(FIFO, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("btpcm: " FIFO);
		return 1;
	}
	for (;;) {
		ssize_t n = read(fd, buf, sizeof(buf)), i, off;

		if (n < 0) {
			if (errno == EINTR)
				continue;
			perror("btpcm: read");
			return 1;
		}
		if (now() >= next) {
			gain = read_gain(&gdb);
			next = now() + 0.25;
			if (gdb != last && !quiet)
				fprintf(stderr, "btpcm: level %d dB\n", gdb);
			last = gdb;
		}
		for (i = 0; i < n / 2; i++)
			buf[i] = (int16_t)((buf[i] * gain) >> 15);
		for (off = 0; off < n; ) {
			ssize_t w = write(1, (char *)buf + off, n - off);

			if (w < 0) {
				if (errno == EINTR)
					continue;
				return 0;	/* bluealsa-cli went away */
			}
			off += w;
		}
	}
}
