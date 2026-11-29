/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * decode.h: audio file decoding for play and music. WAV (PCM), MP3
 * (minimp3, CC0) and AAC in MP4/M4A files (minimp4, CC0, for the file
 * layout; FAAD2, GPL-2.0-or-later, for the sound), all fetched at build
 * time. Output is always 16-bit stereo at the file's own rate.
 * The file kind is taken from its first bytes, not its name.
 */
#ifndef DECODE_H
#define DECODE_H
#include <stdint.h>
#include <stdio.h>

enum dec_kind { DEC_WAV = 1, DEC_MP3, DEC_M4A };

struct dec {
	enum dec_kind kind;
	FILE *f;
	unsigned int rate, channels;	/* channels of the file */
	unsigned long total;		/* frames, 0 if not known */
	char what[80];			/* "MP3, 44100 Hz, 128 kbit/s, stereo" */
	void *priv;
};

/* 0, or -1 with a reason in err */
int dec_open(struct dec *d, const char *path, char *err, size_t errlen);
/* up to max frames of stereo into buf; 0 at the end, -1 on an error */
int dec_read(struct dec *d, int16_t *buf, unsigned int max);
void dec_close(struct dec *d);
#endif
