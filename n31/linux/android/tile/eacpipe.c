// SPDX-License-Identifier: GPL-2.0
/*
 * eacpipe: Android's sound out through the nano's ALSA driver.
 *
 * Android 1.6-2.3 (AudioHardwareGeneric in libaudioflinger) and the 4.x
 * emulator audio HAL (audio.primary.goldfish) write 16-bit stereo 44100 Hz
 * PCM to /dev/eac, the emulator's sound device, with plain write()s and no
 * ioctls. Stage 1 makes that path a FIFO (the Android root gets
 * "symlink /eac /dev/eac") and starts this program before Android, which
 * reads the FIFO and plays it with nanosnd.h (/dev/snd/pcmC0D0p).
 *
 *   eacpipe FIFO ROOT
 * FIFO is opened read/write (no end of file when AudioFlinger closes it),
 * then the program chroots into ROOT, where stage 1 has bind-mounted the
 * kernel's /dev, so it can open the sound card again after Android's
 * init has put its own /dev in place.
 *
 * Ear safety: the level is the kernel driver's (it starts at -36 dB and
 * never goes above its -20 dB ceiling, kernel/arch/arm/mach-nano7/audio.c).
 * This program never touches the volume control. Android's volume keys
 * scale the samples in AudioFlinger, below that level.
 * After 2 s without data the stream is stopped (no DMA while silent).
 */
#include <poll.h>
#include <stdio.h>

#include "nanosnd.h"

int main(int argc, char **argv)
{
	static int16_t buf[2048];	/* 1024 frames */
	struct nsnd s = { .fd = -1 };
	size_t have = 0;
	int fd, open_ = 0;

	if (argc != 3)
		return 2;
	fd = open(argv[1], O_RDWR | O_CLOEXEC);
	if (fd < 0 || chroot(argv[2]) || chdir("/")) {
		perror("eacpipe");
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	fprintf(stderr, "eacpipe: ready\n");
	for (;;) {
		struct pollfd p = { fd, POLLIN, 0 };
		ssize_t n;

		if (poll(&p, 1, open_ ? 2000 : -1) == 0) {
			nsnd_close(&s, 1);
			open_ = 0;
			have = 0;
			continue;
		}
		n = read(fd, (char *)buf + have, sizeof(buf) - have);
		if (n <= 0)
			continue;
		have += n;
		if (!open_) {
			int r = nsnd_open(&s, 44100, 1024, 4);

			if (r) {
				fprintf(stderr, "eacpipe: no sound card (%d)\n", r);
				have = 0;
				sleep(1);
				continue;
			}
			open_ = 1;
		}
		if (have >= 4) {
			size_t frames = have / 4;

			if (nsnd_write(&s, buf, frames) < 0) {
				nsnd_close(&s, 0);
				open_ = 0;
			}
			memmove(buf, (char *)buf + frames * 4, have - frames * 4);
			have -= frames * 4;
		}
	}
}
