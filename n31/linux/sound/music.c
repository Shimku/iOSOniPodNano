// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * music: plays the songs already on the iPod. The library is the one the
 * iPod itself uses (iPod_Control/iTunes/iTunesCDB or iTunesDB, see
 * itdb.c), opened read-only; nothing on the iPod is changed.
 *
 *   Songs list   drag to scroll, tap a song to play it
 *   Now Playing  previous / play-pause / next, "< Songs" goes back
 *   Buttons      Play: pause or play, Vol+/Vol-: level (2 dB steps, never
 *                above the driver's ceiling), Power: songs list,
 *                Home: stop and leave
 *
 *   music --list [DIR]   prints the library (of the iPod, or of a copy
 *                        whose iPod_Control is in DIR) and exits
 *
 * Files: MP3, AAC (M4A) and WAV (decode.c). Songs bought with DRM cannot
 * be played. Output goes through the ALSA driver, whose level starts at
 * -36 dB and is held at or below nano7_audio.max_db (-20 dB unless raised).
 */
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>

#include "ui.h"
#include "nanosnd.h"
#include "decode.h"
#include "itdb.h"

#define MOUNT    "/mnt/ipod"
#define PERIOD   1024
#define PERIODS  4

#define C_BG     0xff0d1117u
#define C_BAR    0xff161b22u
#define C_ROW    0xff1c2330u
#define C_SEL    0xff3a2a1au
#define C_TEXT   0xffe6edf3u
#define C_DIM    0xff8b949eu
#define C_ACC    0xffd9480fu
#define C_BTN    0xff21262du

#define ROW_H    36
#define LIST_Y   26

static struct library lib;
static volatile sig_atomic_t paused_draw, resumed_draw;

/* ---- playback (a thread of its own) ---- */
static struct {
	pthread_mutex_t m;
	pthread_cond_t c;
	int want;		/* song to start, -1 none */
	int stop;		/* stop playing */
	int quit;
	int paused;
	int cur;		/* song playing (or paused), -1 none */
	unsigned long pos, total;	/* frames of the song */
	unsigned int rate;
	char what[80];
	char msg[96];
	int changed;		/* something to redraw */
} P = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, -1, 0, 0, 0, -1, 0, 0, 0, "", "", 1 };

static void say(const char *fmt, const char *a, const char *b)
{
	printf(fmt, a, b);
	fflush(stdout);
}

/* the output stays open from one song to the next, so nothing queued in
 * it is lost between songs; closed on pause, stop and at the end */
static struct nsnd snd = { .fd = -1 };
static unsigned int open_rate;

static void out_close(int drain)
{
	if (snd.fd >= 0)
		nsnd_close(&snd, drain);
	snd.fd = -1;
	open_rate = 0;
}

/* plays song i; returns the next song to play, or -1 */
static int play_song(int i)
{
	static int16_t in[PERIOD * 2], out[PERIOD * 2 * 2];
	struct track *t = &lib.t[i];
	uint32_t step = 0, frac = 0;
	int prev[2] = { 0, 0 }, r, next = -1, ended = 0;
	char err[80];
	struct dec d;

	if (dec_open(&d, t->path, err, sizeof(err)) < 0) {
		pthread_mutex_lock(&P.m);
		snprintf(P.msg, sizeof(P.msg), "Cannot play: %s", err);
		P.cur = i;
		P.changed = 1;
		pthread_mutex_unlock(&P.m);
		say("music: cannot play '%s': %s\n", t->title, err);
		return -2;
	}
	pthread_mutex_lock(&P.m);
	P.cur = i;
	P.pos = 0;
	P.total = d.total;
	P.rate = d.rate;
	P.msg[0] = 0;
	snprintf(P.what, sizeof(P.what), "%s", d.what);
	P.changed = 1;
	pthread_mutex_unlock(&P.m);
	printf("music: playing %d/%d '%s' by '%s' (%s)\n", i + 1, lib.n, t->title,
	       t->artist ? t->artist : "", d.what);
	fflush(stdout);

	for (;;) {
		int n, k = 0;

		pthread_mutex_lock(&P.m);
		while (P.paused && P.want < 0 && !P.stop && !P.quit) {
			out_close(0);		/* the driver mutes when closed */
			pthread_cond_wait(&P.c, &P.m);
		}
		if (P.want >= 0 || P.stop || P.quit) {
			pthread_mutex_unlock(&P.m);
			break;
		}
		pthread_mutex_unlock(&P.m);

		n = dec_read(&d, in, PERIOD);
		if (n <= 0) {
			if (n < 0)
				say("music: read error in '%s'%s\n", t->title, "");
			else
				say("music: end of '%s'%s\n", t->title, "");
			next = i + 1 < lib.n ? i + 1 : -1;
			ended = 1;
			break;
		}
		if (open_rate != (d.rate == 48000 ? 48000u : 44100u)) {
			unsigned int o = d.rate == 48000 ? 48000 : 44100;

			out_close(1);
			if ((r = nsnd_open(&snd, o, PERIOD, PERIODS)) < 0) {
				say("music: cannot open the sound output: %s%s\n", strerror(-r), "");
				break;
			}
			open_rate = o;
		}
		step = (uint32_t)(((uint64_t)d.rate << 16) / (unsigned int)open_rate);
		for (int f = 0; f < n; f++) {
			int l = in[2 * f], rr = in[2 * f + 1];

			if (step == 0x10000) {
				out[2 * k] = l;
				out[2 * k + 1] = rr;
				k++;
				continue;
			}
			while (frac < 0x10000 && k < PERIOD * 2) {
				out[2 * k] = prev[0] + (int)(((int64_t)(l - prev[0]) * frac) >> 16);
				out[2 * k + 1] = prev[1] + (int)(((int64_t)(rr - prev[1]) * frac) >> 16);
				k++;
				frac += step;
			}
			frac -= 0x10000;
			prev[0] = l;
			prev[1] = rr;
		}
		if (nsnd_write(&snd, out, k) < 0) {
			say("music: sound output failed%s%s\n", "", "");
			break;
		}
		pthread_mutex_lock(&P.m);
		P.pos += n;
		P.rate = d.rate;
		pthread_mutex_unlock(&P.m);
	}
	if (!ended)
		out_close(0);		/* stopped, or another song chosen */
	dec_close(&d);
	return next;
}

static void *player(void *arg)
{
	int fails = 0;

	(void)arg;
	pthread_mutex_lock(&P.m);
	for (;;) {
		int i, next;

		while (P.want < 0 && !P.quit)
			pthread_cond_wait(&P.c, &P.m);
		if (P.quit)
			break;
		i = P.want;
		P.want = -1;
		P.stop = 0;
		pthread_mutex_unlock(&P.m);

		next = play_song(i);
		if (next == -2) {		/* could not open: try the next one */
			next = ++fails < lib.n && i + 1 < lib.n ? i + 1 : -1;
		} else {
			fails = 0;
		}
		pthread_mutex_lock(&P.m);
		if (P.want < 0 && !P.stop && !P.quit) {
			P.want = next;
			if (next < 0) {
				pthread_mutex_unlock(&P.m);
				out_close(1);	/* let the last song finish */
				pthread_mutex_lock(&P.m);
				P.cur = P.msg[0] ? P.cur : -1;
				P.paused = 0;
				printf("music: stopped\n");
				fflush(stdout);
			}
		}
		P.changed = 1;
	}
	pthread_mutex_unlock(&P.m);
	return NULL;
}

static void start(int i)
{
	pthread_mutex_lock(&P.m);
	P.want = i;
	P.paused = 0;
	P.changed = 1;
	pthread_cond_signal(&P.c);
	pthread_mutex_unlock(&P.m);
}

static void toggle(void)
{
	pthread_mutex_lock(&P.m);
	if (P.cur < 0) {
		pthread_mutex_unlock(&P.m);
		if (lib.n)
			start(0);
		return;
	}
	P.paused = !P.paused;
	P.changed = 1;
	printf("music: %s\n", P.paused ? "paused" : "playing again");
	fflush(stdout);
	pthread_cond_signal(&P.c);
	pthread_mutex_unlock(&P.m);
}

static void volume(int delta)
{
	long v, mn, mx;

	if (nsnd_ctl(NSND_VOLUME, 0, &v, &mn, &mx) < 0)
		return;
	v += delta;
	if (v > mx)
		v = mx;
	if (v < mn)
		v = mn;
	if (nsnd_ctl(NSND_VOLUME, 1, &v, NULL, NULL) == 0) {
		printf("music: volume %ld dB\n", v);
		fflush(stdout);
	}
}

/* ---- screens ---- */
static int view_now;		/* 0 songs list, 1 now playing */
static int scroll;		/* list offset in pixels */
static int pressed_btn = -1;

static int list_h(void) { return lib.n * ROW_H; }

static int max_scroll(void)
{
	int m = list_h() - (VH - LIST_Y);

	return m > 0 ? m : 0;
}

static void tri(int x, int y, int h, int right, uint32_t c)
{
	for (int i = 0; i < h; i++) {
		int w = (i < h / 2 ? i : h - 1 - i) + 1;

		ui_rect(right ? x : x + h / 2 - w, y + i, w, 1, c);
	}
}

static void fmt_time(char *b, size_t n, unsigned long s)
{
	snprintf(b, n, "%lu:%02lu", s / 60, s % 60);
}

static void draw_bar(const char *left, const char *right)
{
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, left, 1, C_TEXT, 200);
	if (right)
		ui_text(VW - 8 - ui_text_w(right, 1), 8, right, 1, C_DIM, 0);
}

static void draw_list(int cur)
{
	char right[48];

	ui_rect(0, 0, VW, VH, C_BG);
	if (cur >= 0)
		snprintf(right, sizeof(right), "%d songs   Now Playing >", lib.n);
	else
		snprintf(right, sizeof(right), "%d songs", lib.n);
	for (int i = 0; i < lib.n; i++) {
		int y = LIST_Y + i * ROW_H - scroll;
		struct track *t = &lib.t[i];
		char sub[160];

		if (y + ROW_H < LIST_Y || y >= VH)
			continue;
		ui_rect(0, y, VW - 6, ROW_H - 2, i == cur ? C_SEL : C_ROW);
		ui_text(10, y + 4, t->title, 2, i == cur ? C_ACC : C_TEXT, VW - 26);
		snprintf(sub, sizeof(sub), "%s%s%s", t->artist ? t->artist : "",
			 t->artist && t->album ? "  -  " : "", t->album ? t->album : "");
		ui_text(10, y + 23, sub, 1, C_DIM, VW - 26);
	}
	if (max_scroll()) {
		int vh = VH - LIST_Y, h = vh * vh / list_h();

		ui_rect(VW - 4, LIST_Y + (vh - h) * scroll / max_scroll(), 3, h, C_DIM);
	}
	draw_bar("Songs", right);
}

#define NP_Y 164
#define NP_H 48
static void btn_box(int b, int *x, int *w)
{
	*w = 80;
	*x = 76 + b * 100;
}

static void draw_now(void)
{
	char a[24], b[24], line[64], right[24];
	unsigned long pos, total, rate;
	int cur, paused, x, w;
	char what[80], msg[96];
	struct track *t;
	long v = 0, mn = 0, mx = 0;

	pthread_mutex_lock(&P.m);
	cur = P.cur;
	paused = P.paused;
	pos = P.pos;
	total = P.total;
	rate = P.rate ? P.rate : 44100;
	snprintf(what, sizeof(what), "%s", P.what);
	snprintf(msg, sizeof(msg), "%s", P.msg);
	pthread_mutex_unlock(&P.m);

	ui_rect(0, 0, VW, VH, C_BG);
	snprintf(right, sizeof(right), cur >= 0 ? "%d of %d" : "%d songs", cur + 1, lib.n);
	if (cur < 0)
		snprintf(right, sizeof(right), "%d songs", lib.n);
	draw_bar("< Songs", right);
	if (cur < 0 || cur >= lib.n) {
		ui_text_c(VW / 2, 100, "Nothing playing", 2, C_DIM);
		return;
	}
	t = &lib.t[cur];
	if (ui_text_w(t->title, 2) <= VW - 24)
		ui_text_c(VW / 2, 40, t->title, 2, C_TEXT);
	else
		ui_text(12, 40, t->title, 2, C_TEXT, VW - 24);
	ui_text_c(VW / 2, 66, t->artist ? t->artist : "", 1, C_ACC);
	ui_text_c(VW / 2, 80, t->album ? t->album : "", 1, C_DIM);
	ui_text_c(VW / 2, 98, msg[0] ? msg : what, 1, msg[0] ? 0xffff7b72u : C_DIM);

	ui_rect(24, 122, VW - 48, 6, C_BTN);
	if (total)
		ui_rect(24, 122, (int)((VW - 48) * (pos > total ? total : pos) / total), 6, C_ACC);
	fmt_time(a, sizeof(a), pos / rate);
	if (total)
		fmt_time(b, sizeof(b), total / rate);
	else
		snprintf(b, sizeof(b), "-:--");
	ui_text(24, 134, a, 1, C_DIM, 0);
	ui_text(VW - 24 - ui_text_w(b, 1), 134, b, 1, C_DIM, 0);

	for (int i = 0; i < 3; i++) {
		btn_box(i, &x, &w);
		ui_round(x, NP_Y, w, NP_H, 10, i == pressed_btn ? C_ACC : C_BTN);
	}
	btn_box(0, &x, &w);			/* |<< */
	ui_rect(x + 22, NP_Y + 14, 3, 20, C_TEXT);
	tri(x + 26, NP_Y + 14, 20, 0, C_TEXT);
	tri(x + 38, NP_Y + 14, 20, 0, C_TEXT);
	btn_box(1, &x, &w);			/* play or pause */
	if (paused) {
		tri(x + 32, NP_Y + 12, 24, 1, C_TEXT);
	} else {
		ui_rect(x + 30, NP_Y + 13, 7, 22, C_TEXT);
		ui_rect(x + 43, NP_Y + 13, 7, 22, C_TEXT);
	}
	btn_box(2, &x, &w);			/* >>| */
	tri(x + 24, NP_Y + 14, 20, 1, C_TEXT);
	tri(x + 36, NP_Y + 14, 20, 1, C_TEXT);
	ui_rect(x + 56, NP_Y + 14, 3, 20, C_TEXT);

	if (nsnd_ctl(NSND_VOLUME, 0, &v, &mn, &mx) == 0) {
		snprintf(line, sizeof(line), "Volume %ld dB (highest %ld)%s", v, mx, paused ? "   paused" : "");
		ui_text_c(VW / 2, 224, line, 1, C_DIM);
	}
}

static void draw(void)
{
	int cur;

	if (paused_draw)
		return;
	pthread_mutex_lock(&P.m);
	cur = P.cur;
	P.changed = 0;
	pthread_mutex_unlock(&P.m);
	if (view_now)
		draw_now();
	else
		draw_list(cur);
	ui_flush();
}

static void draw_message(const char *a, const char *b)
{
	ui_rect(0, 0, VW, VH, C_BG);
	draw_bar("Music", NULL);
	ui_text_c(VW / 2, 80, a, 2, C_TEXT);
	ui_text_c(VW / 2, 110, b, 1, C_DIM);
	ui_text_c(VW / 2, 200, "Hold Power 1 s: back", 1, C_DIM);
	ui_flush();
}

static int btn_at(int x, int y)
{
	int bx, w;

	if (y < NP_Y - 6 || y >= NP_Y + NP_H + 6)
		return -1;
	for (int i = 0; i < 3; i++) {
		btn_box(i, &bx, &w);
		if (x >= bx - 8 && x < bx + w + 8)
			return i;
	}
	return -1;
}

static void now_button(int b)
{
	int cur;

	pthread_mutex_lock(&P.m);
	cur = P.cur;
	unsigned long secs = P.rate ? P.pos / P.rate : 0;
	pthread_mutex_unlock(&P.m);
	if (b == 1) {
		toggle();
	} else if (cur >= 0 && b == 0) {
		start(secs >= 3 || cur == 0 ? cur : cur - 1);	/* to the start, or the one before */
	} else if (cur >= 0 && b == 2 && cur + 1 < lib.n) {
		start(cur + 1);
	}
}

static void on_sig(int s)
{
	if (s == SIGUSR1)
		paused_draw = 1;
	else {
		paused_draw = 0;
		resumed_draw = 1;
	}
}

static int list_only(void)
{
	for (int i = 0; i < lib.n; i++) {
		struct track *t = &lib.t[i];

		printf("%3d  %s | %s | %s | %u:%02u | %s\n", i + 1, t->title, t->artist ? t->artist : "",
		       t->album ? t->album : "", t->ms / 60000, t->ms / 1000 % 60, t->path);
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct ui_touch t = { 0 };
	int ts, bt, tty, down_x = 0, down_y = 0, down_scroll = 0, dragging = 0;
	char err[96];
	pthread_t th;
	unsigned long last = 0;
	FILE *f;

	const char *root = argc > 2 ? argv[2] : MOUNT;

	if (itdb_load(&lib, root, err, sizeof(err)) < 0) {
		printf("music: %s\n", err);
		if (argc > 1)
			return 1;
	} else {
		printf("music: library %s, %d songs\n", lib.source, lib.n);
		if (argc > 1 && !strcmp(argv[1], "--list"))
			return list_only();
	}
	fflush(stdout);
	if (argc > 1) {
		fprintf(stderr, "usage: music [--list [DIR]]\n");
		return 2;
	}
	if (ui_open() < 0 || (ts = ui_input("touch")) < 0) {
		fprintf(stderr, "music: no screen or touch\n");
		return 1;
	}
	bt = ui_input("buttons");
	tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
	if (tty >= 0)
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	signal(SIGUSR1, on_sig);
	signal(SIGUSR2, on_sig);
	f = fopen("/tmp/term.pid", "w");	/* doom or paint from the serial shell pause us */
	if (f) {
		fprintf(f, "%d\n", getpid());
		fclose(f);
	}
	if (!lib.n) {
		struct pollfd p = { bt, POLLIN, 0 };
		struct input_event e;

		draw_message(lib.source[0] ? "No songs on this iPod" : "No music library found",
			     lib.source[0] ? lib.source : "iPod_Control/iTunes/iTunesCDB or iTunesDB");
		printf("music: ready\n");
		fflush(stdout);
		for (;;) {
			if (bt < 0 || poll(&p, 1, -1) < 0)
				break;
			if (read(bt, &e, sizeof(e)) == sizeof(e) && e.type == EV_KEY && e.value == 1 &&
			    e.code == KEY_HOME)
				break;
		}
		printf("music: back\n");
		return 0;
	}
	pthread_create(&th, NULL, player, NULL);
	draw();
	printf("music: ready\n");
	fflush(stdout);

	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		struct input_event e;
		int redraw = 0, quit = 0;

		poll(p, bt >= 0 ? 2 : 1, 200);
		if (resumed_draw) {
			resumed_draw = 0;
			ui_drain(ts);
			ui_drain(bt);
			redraw = 1;
		}
		while (read(ts, &e, sizeof(e)) == sizeof(e)) {
			if (!ui_touch_event(&t, &e) || paused_draw)
				continue;
			if (t.down && !t.was) {
				down_x = t.x;
				down_y = t.y;
				down_scroll = scroll;
				dragging = 0;
				if (view_now && (pressed_btn = btn_at(t.x, t.y)) >= 0)
					redraw = 1;
			} else if (t.down && t.was && !view_now) {
				if (abs(t.y - down_y) > 10)
					dragging = 1;
				if (dragging) {
					scroll = down_scroll - (t.y - down_y);
					if (scroll < 0)
						scroll = 0;
					if (scroll > max_scroll())
						scroll = max_scroll();
					redraw = 1;
				}
			} else if (!t.down && t.was) {
				if (view_now) {
					if (pressed_btn >= 0 && btn_at(t.x, t.y) == pressed_btn)
						now_button(pressed_btn);
					else if (pressed_btn < 0 && t.y < 32 && t.x < 120)
						view_now = 0;
					pressed_btn = -1;
				} else if (!dragging) {
					if (t.y < 32 && t.x > VW - 160 && P.cur >= 0) {
						view_now = 1;
					} else if (t.y >= LIST_Y) {
						int i = (t.y - LIST_Y + scroll) / ROW_H;

						if (i >= 0 && i < lib.n) {
							start(i);
							view_now = 1;
						}
					}
				}
				(void)down_x;
				redraw = 1;
			}
			t.was = t.down;
		}
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e)) {
			if (e.type != EV_KEY || e.value != 1 || paused_draw)
				continue;
			if (e.code == KEY_PLAYPAUSE)
				toggle();
			else if (e.code == KEY_VOLUMEUP)
				volume(2);
			else if (e.code == KEY_VOLUMEDOWN)
				volume(-2);
			else if (e.code == KEY_POWER)
				view_now = !view_now;
			else if (e.code == KEY_HOME)
				quit = 1;
			redraw = 1;
		}
		if (quit)
			break;
		pthread_mutex_lock(&P.m);
		if (P.changed)
			redraw = 1;
		pthread_mutex_unlock(&P.m);
		if (view_now && ui_ms() - last >= 500)
			redraw = 1;		/* the time line */
		if (redraw && !paused_draw) {
			draw();
			last = ui_ms();
		}
	}
	pthread_mutex_lock(&P.m);
	P.quit = 1;
	pthread_cond_signal(&P.c);
	pthread_mutex_unlock(&P.m);
	pthread_join(th, NULL);
	itdb_free(&lib);
	printf("music: back\n");
	return 0;
}
