// SPDX-License-Identifier: GPL-2.0
/*
 * play: plays a WAV or MP3 file through the iPod nano's headphones.
 *
 *   play FILE        WAV (8/16/24/32-bit PCM), MP3, or AAC in an M4A/MP4
 *                    file; a name that is not found as given is looked
 *                    for under /mnt/ipod
 *   play -t [HZ [S]] a test tone (default 440 Hz for 3 s, at -12 dBFS)
 *   vol [DB|+|-]     shows or sets the headphone level (also play -v)
 *
 * While playing: Vol+/Vol- (or + and -) change the level by 2 dB, Play
 * (or space) pauses, q stops. The kernel driver keeps the level at or
 * under its ceiling (nano7_audio.max_db, -20 dB unless raised).
 * Decoding is in decode.c (minimp3, minimp4, FAAD2; fetched at build time).
 */
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>

#include "nanosnd.h"
#include "decode.h"

#define OUT_RATE 44100
#define PERIOD 1024
#define PERIODS 4

static struct nsnd snd;
static volatile sig_atomic_t stop;
static struct termios tio_saved;
static int tio_ok, paused;
static long level_db = -100;

static void on_sig(int s) { (void)s; stop = 1; }

static void tty_raw(void)
{
	struct termios t;

	if (tcgetattr(0, &tio_saved) < 0)
		return;
	t = tio_saved;
	t.c_lflag &= ~(ICANON | ECHO);
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 0;
	tio_ok = tcsetattr(0, TCSANOW, &t) == 0;
}

static void tty_restore(void)
{
	if (tio_ok)
		tcsetattr(0, TCSANOW, &tio_saved);
}

static int vol_show(void)
{
	long v, mn, mx, on = 0;

	if (nsnd_ctl(NSND_VOLUME, 0, &v, &mn, &mx) < 0) {
		fprintf(stderr, "vol: no sound card\n");
		return 1;
	}
	nsnd_ctl(NSND_SWITCH, 0, &on, NULL, NULL);
	printf("volume %ld dB (range %ld to %ld dB)%s\n", v, mn, mx, on ? "" : ", muted");
	level_db = v;
	return 0;
}

static int vol_step(long d)
{
	long v;

	if (nsnd_ctl(NSND_VOLUME, 0, &v, NULL, NULL) < 0)
		return -1;
	v += d;
	if (nsnd_ctl(NSND_VOLUME, 1, &v, NULL, NULL) < 0)
		return -1;
	level_db = v;
	return 0;
}

static int vol_cmd(const char *arg)
{
	long v;

	if (!arg)
		return vol_show();
	if (!strcmp(arg, "+") || !strcmp(arg, "up"))
		vol_step(2);
	else if (!strcmp(arg, "-") || !strcmp(arg, "down"))
		vol_step(-2);
	else {
		v = strtol(arg, NULL, 10);
		if (nsnd_ctl(NSND_VOLUME, 1, &v, NULL, NULL) < 0) {
			fprintf(stderr, "vol: no sound card\n");
			return 1;
		}
	}
	return vol_show();
}

/* keys from term (Vol+/- arrive as arrow keys, Play as Enter) */
static void keys(void)
{
	unsigned char c[16];
	int n = read(0, c, sizeof(c)), i;

	for (i = 0; i < n; i++) {
		if (c[i] == 0x1b && i + 2 < n && c[i + 1] == '[') {
			if (c[i + 2] == 'A')
				vol_step(2);
			if (c[i + 2] == 'B')
				vol_step(-2);
			i += 2;
		} else if (c[i] == '+' || c[i] == '=') {
			vol_step(2);
		} else if (c[i] == '-') {
			vol_step(-2);
		} else if (c[i] == ' ' || c[i] == '\r' || c[i] == '\n') {
			paused = !paused;
		} else if (c[i] == 'q' || c[i] == 3) {
			stop = 1;
		}
	}
}

/* ---- output: any rate, 1 or 2 channels in; 44.1/48 kHz stereo out ---- */
static int16_t outbuf[PERIOD * 2];
static unsigned int outn;
static uint32_t in_rate, step, frac;	/* 16.16 resampling */
static int16_t prev[2];
static unsigned long in_frames;
static time_t last_shown;

static void status(int force)
{
	time_t now = time(NULL);
	unsigned long s = in_frames / (in_rate ? in_rate : 1);

	if (!force && now == last_shown)
		return;
	last_shown = now;
	printf("\r  %lu:%02lu  %ld dB%s   ", s / 60, s % 60, level_db, paused ? "  paused" : "");
	fflush(stdout);
}

static int flush_out(void)
{
	int r;

	while (paused && !stop) {
		static const int16_t quiet[PERIOD * 2];

		keys();
		status(0);
		if (nsnd_write(&snd, quiet, PERIOD) < 0)
			return -1;
	}
	r = nsnd_write(&snd, outbuf, outn);
	outn = 0;
	keys();
	status(0);
	return r;
}

static int out_frame(int l, int r)
{
	outbuf[2 * outn] = l;
	outbuf[2 * outn + 1] = r;
	if (++outn == PERIOD)
		return flush_out();
	return 0;
}

/* frames: interleaved, ch channels; resampled linearly when needed */
static int push(const int16_t *f, unsigned int n, unsigned int ch)
{
	unsigned int i;

	for (i = 0; i < n && !stop; i++) {
		int l = f[i * ch], r = ch > 1 ? f[i * ch + 1] : l;

		in_frames++;
		if (step == 0x10000) {
			if (out_frame(l, r) < 0)
				return -1;
			continue;
		}
		while (frac < 0x10000) {
			int a = prev[0] + (int)(((int64_t)(l - prev[0]) * frac) >> 16);
			int b = prev[1] + (int)(((int64_t)(r - prev[1]) * frac) >> 16);

			if (out_frame(a, b) < 0)
				return -1;
			frac += step;
		}
		frac -= 0x10000;
		prev[0] = l;
		prev[1] = r;
	}
	return 0;
}

static int start_out(uint32_t rate)
{
	uint32_t out = rate == 48000 ? 48000 : OUT_RATE;
	int r = nsnd_open(&snd, out, PERIOD, PERIODS);

	if (r < 0) {
		fprintf(stderr, "play: cannot open %s: %s\n", NSND_PCM, strerror(-r));
		return -1;
	}
	in_rate = rate;
	step = (uint32_t)(((uint64_t)rate << 16) / out);
	frac = 0;
	vol_show();
	return 0;
}

static int play_file(const char *path)
{
	static int16_t buf[1024 * 2];
	char err[96];
	struct dec d;
	int n = 0;

	if (dec_open(&d, path, err, sizeof(err)) < 0) {
		fprintf(stderr, "play: %s: %s\n", path, err);
		return -1;
	}
	printf("%s\n", d.what);
	if (d.total && d.rate)
		printf("length %lu:%02lu\n", d.total / d.rate / 60, d.total / d.rate % 60);
	if (start_out(d.rate) < 0) {
		dec_close(&d);
		return -1;
	}
	while (!stop && (n = dec_read(&d, buf, 1024)) > 0) {
		if (d.rate != in_rate)		/* HE-AAC tells its real rate late */
			step = (uint32_t)(((uint64_t)d.rate << 16) / snd.rate), in_rate = d.rate;
		if (push(buf, n, 2) < 0)
			break;
	}
	dec_close(&d);
	return n < 0 ? -1 : 0;
}

static int tone(unsigned int hz, unsigned int secs)
{
	unsigned int i, n = OUT_RATE * secs;
	int16_t fr[2 * 256];
	double ph = 0, d = 2 * M_PI * hz / OUT_RATE;

	printf("tone, %u Hz for %u s at -12 dBFS\n", hz, secs);
	if (start_out(OUT_RATE) < 0)
		return -1;
	while (n && !stop) {
		unsigned int k = n < 256 ? n : 256;

		for (i = 0; i < k; i++) {
			int16_t v = (int16_t)(8192 * sin(ph));

			ph += d;
			if (ph > 2 * M_PI)
				ph -= 2 * M_PI;
			fr[2 * i] = fr[2 * i + 1] = v;
		}
		if (push(fr, k, 2) < 0)
			return -1;
		n -= k;
	}
	return 0;
}

static void find_media(const char *name, char *used, size_t len)
{
	struct stat st;

	snprintf(used, len, "%s", name);
	if (stat(used, &st) < 0 && name[0] != '/')
		snprintf(used, len, "/mnt/ipod/%s", name);
}

int main(int argc, char **argv)
{
	const char *me = strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 : argv[0];
	char path[512];
	int r;

	if (!strcmp(me, "vol"))
		return vol_cmd(argc > 1 ? argv[1] : NULL);
	if (argc > 1 && !strcmp(argv[1], "-v"))
		return vol_cmd(argc > 2 ? argv[2] : NULL);
	if (argc < 2 || !strcmp(argv[1], "-h")) {
		printf("usage: play FILE (.wav .mp3 .m4a; names are also looked for in /mnt/ipod)\n"
		       "       play -t [HZ [SECONDS]]   test tone\n"
		       "       vol [DB|+|-]             headphone level\n"
		       "keys: Vol+/Vol- level, Play pause, q stop\n");
		return argc < 2;
	}
	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);
	tty_raw();
	if (!strcmp(argv[1], "-t")) {
		r = tone(argc > 2 ? atoi(argv[2]) : 440, argc > 3 ? atoi(argv[3]) : 3);
	} else {
		find_media(argv[1], path, sizeof(path));
		printf("%s\n", path);
		r = play_file(path);
	}
	if (snd.fd > 0 && outn)
		flush_out();
	if (snd.fd > 0) {
		status(1);
		printf("\n");
		nsnd_close(&snd, !stop);
		if (snd.xruns)
			printf("play: %lu underruns\n", snd.xruns);
	}
	tty_restore();
	return r < 0;
}
