// SPDX-License-Identifier: GPL-2.0
/*
 * android: the Android tile. Lists the Android images on the iPod
 * (/mnt/ipod/Android/android-*.sqfs, put there by android-extra) and
 * starts the one tapped: it writes the path to /tmp/android.go, where PID 1
 * (android/tile/init) picks it up, stops Linux's programs and runs stage 1
 * (android/rootfs/init): the image is mounted read-only from the iPod and
 * every write Android makes stays in RAM. Nothing is written to the iPod.
 * Home goes back to the launcher. From Android, the way back is holding
 * Home for 2 s (the kernel restarts the iPod, buttons.c).
 */
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>

#include "ui.h"

#define C_BG   0xff0d1117u
#define C_BAR  0xff161b22u
#define C_TEXT 0xffe6edf3u
#define C_DIM  0xff8b949eu
#define C_ROW  0xff21262du
#define C_GO   0xff3ddc84u	/* Android green */
#define DIR_   "/mnt/ipod/Android"
#define MAXI   8

/* measured in NanoEmu with this tile, from Start to the home screen at the
 * BT-off level (android/README.md), shown next to each image */
static const struct { const char *rel, *name, *note; } known[] = {
	{ "1.6", "Android 1.6 Donut", "home in about 25 s (emulator)" },
	{ "2.2", "Android 2.2 Froyo", "home in about 30 s, no keyboard (emulator)" },
	{ "2.3", "Android 2.3.7 Gingerbread", "home in about 55 s (emulator)" },
	{ "4.0", "Android 4.0.4 Ice Cream Sandwich", "about 60 s, slow, no keyboard (emulator)" },
	{ "4.4", "Android 4.4.2 KitKat", "home in 2 min, very slow (emulator)" },
};

static struct { char file[64], rel[8], name[48], note[48]; long mb; } img[MAXI];
static int n, sel = -1;
static char msg[80];

static void scan(void)
{
	DIR *d = opendir(DIR_);
	struct dirent *e;

	n = 0;
	if (!d)
		return;
	while ((e = readdir(d)) && n < MAXI) {
		const char *s = e->d_name;
		size_t l = strlen(s);
		struct stat st;
		char p[160];

		if (l < 14 || l >= sizeof(img[0].file) || strncasecmp(s, "android-", 8) ||
		    strcasecmp(s + l - 5, ".sqfs"))
			continue;
		snprintf(p, sizeof(p), DIR_ "/%s", s);
		if (stat(p, &st) || !S_ISREG(st.st_mode))
			continue;
		snprintf(img[n].file, sizeof(img[n].file), "%s", s);
		memcpy(img[n].rel, s + 8, l - 13 < sizeof(img[n].rel) ? l - 13 : sizeof(img[n].rel) - 1);
		img[n].rel[l - 13 < sizeof(img[n].rel) ? l - 13 : sizeof(img[n].rel) - 1] = 0;
		memcpy(img[n].name, "Android ", 8);
		strcpy(img[n].name + 8, img[n].rel);	/* rel: at most 7 characters */
		img[n].note[0] = 0;
		for (unsigned k = 0; k < sizeof(known) / sizeof(known[0]); k++)
			if (!strcmp(known[k].rel, img[n].rel)) {
				snprintf(img[n].name, sizeof(img[n].name), "%s", known[k].name);
				snprintf(img[n].note, sizeof(img[n].note), "%s", known[k].note);
			}
		img[n].mb = (long)(st.st_size >> 20);
		n++;
	}
	closedir(d);
	/* sort by version */
	for (int i = 1; i < n; i++)
		for (int j = i; j > 0 && strcmp(img[j - 1].rel, img[j].rel) > 0; j--) {
			__typeof__(img[0]) t = img[j];
			img[j] = img[j - 1];
			img[j - 1] = t;
		}
}

static long mem_mb(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	char l[80];
	long v = -1;

	if (!f)
		return -1;
	while (fgets(l, sizeof(l), f))
		if (!strncmp(l, "MemAvailable:", 13))
			v = strtol(l + 13, NULL, 10) / 1024;
	fclose(f);
	return v;
}

#define ROW_Y(i) (30 + (i) * 26)
#define GO_X 292
#define GO_Y 190

static void draw(int starting)
{
	char line[96];

	ui_rect(0, 0, VW, VH, C_BG);
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, "Android", 1, C_GO, 0);
	snprintf(line, sizeof(line), "%ld MB free  Home: back", mem_mb());
	ui_text(VW - 8 - ui_text_w(line, 1), 8, line, 1, C_DIM, 0);
	if (starting) {
		ui_text_c(VW / 2, 70, img[sel].name, 2, C_TEXT);
		ui_text_c(VW / 2, 100, "Starting. The screen stays black", 1, C_TEXT);
		ui_text_c(VW / 2, 112, "until Android draws its home screen.", 1, C_TEXT);
		ui_text_c(VW / 2, 136, "Home: Home  Power: Back  Play: Menu", 1, C_DIM);
		ui_text_c(VW / 2, 148, "Volume +/-: Android's volume", 1, C_DIM);
		ui_text_c(VW / 2, 172, "Hold Home 2 s: back to the iPod.", 1, C_GO);
		ui_text_c(VW / 2, 184, "Nothing is written to the iPod.", 1, C_DIM);
		ui_flush();
		return;
	}
	if (!n) {
		ui_text_c(VW / 2, 80, "No Android images on the iPod.", 1, C_TEXT);
		ui_text_c(VW / 2, 96, "Put android-*.sqfs files in the", 1, C_DIM);
		ui_text_c(VW / 2, 108, "iPod's Android folder (android-extra,", 1, C_DIM);
		ui_text_c(VW / 2, 120, "SUNDAY_RUNBOOK.md Part 7).", 1, C_DIM);
	}
	for (int i = 0; i < n; i++) {
		ui_round(8, ROW_Y(i), VW - 16, 24, 6, i == sel ? 0xff2d4a3au : C_ROW);
		ui_text(16, ROW_Y(i) + 4, img[i].name, 1, C_TEXT, 0);
		snprintf(line, sizeof(line), "%s  %ld MB", img[i].note, img[i].mb);
		ui_text(16, ROW_Y(i) + 14, line, 1, C_DIM, 0);
	}
	if (sel >= 0) {
		ui_round(GO_X, GO_Y, 132, 40, 8, C_GO);
		ui_text_c(GO_X + 66, GO_Y + 16, "Start", 2, 0xff0d1117u);
		ui_text(8, GO_Y + 4, "Back to the iPod from", 1, C_DIM, 0);
		ui_text(8, GO_Y + 16, "Android: hold Home 2 s.", 1, C_DIM, 0);
		ui_text(8, GO_Y + 28, "Writes stay in RAM.", 1, C_DIM, 0);
	} else if (msg[0])
		ui_text(8, GO_Y + 16, msg, 1, C_DIM, 0);
	ui_flush();
}

static int hit(int x, int y)
{
	if (sel >= 0 && x >= GO_X && x < GO_X + 132 && y >= GO_Y && y < GO_Y + 40)
		return 100;
	for (int i = 0; i < n; i++)
		if (y >= ROW_Y(i) && y < ROW_Y(i) + 24 && x >= 8 && x < VW - 8)
			return i;
	return -1;
}

static int start(void)
{
	char p[128];
	FILE *f;

	snprintf(p, sizeof(p), "Android/%s", img[sel].file);
	f = fopen("/tmp/android.go.new", "w");
	if (!f)
		return -1;
	fprintf(f, "%s\n", p);
	fclose(f);
	printf("android: start %s\n", p);
	fflush(stdout);
	return rename("/tmp/android.go.new", "/tmp/android.go");
}

int main(void)
{
	struct ui_touch t = { 0 };
	int ts, bt, tty, down_on = -1;
	unsigned long last;

	if (ui_open() < 0 || (ts = ui_input("touch")) < 0) {
		fprintf(stderr, "android: no screen or touch\n");
		return 1;
	}
	bt = ui_input("buttons");
	tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
	if (tty >= 0)
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	if (access("/dev/binder", F_OK))
		snprintf(msg, sizeof(msg), "This linux.bin has no Android support.");
	scan();
	if (n == 1)
		sel = 0;
	printf("android: %d image(s)\n", n);
	fflush(stdout);
	draw(0);
	last = ui_ms();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		struct input_event e;
		int tap = -2;

		poll(p, bt >= 0 ? 2 : 1, 1000);
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (e.type == EV_KEY && e.value == 1 && e.code == KEY_HOME) {
				printf("android: back\n");
				return 0;
			}
		while (read(ts, &e, sizeof(e)) == sizeof(e)) {
			int in;

			if (!ui_touch_event(&t, &e))
				continue;
			in = hit(t.x, t.y);
			if (t.down && !t.was)
				down_on = in;
			else if (!t.down && t.was && in == down_on)
				tap = in;
			t.was = t.down;
		}
		if (tap == 100 && !msg[0]) {
			draw(1);
			if (start() == 0)
				for (;;)
					pause();	/* PID 1 stops every program now */
			snprintf(msg, sizeof(msg), "Could not start (%s).", strerror(errno));
			sel = -1;
			draw(0);
		} else if (tap >= 0 && tap < n && !msg[0]) {
			sel = tap;
			draw(0);
		} else if (ui_ms() - last >= 2000) {
			draw(0);
			last = ui_ms();
		}
	}
}
