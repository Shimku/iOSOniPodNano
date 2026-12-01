// SPDX-License-Identifier: GPL-2.0
/*
 * sailfish: the Sailfish tile. Starts the Sailfish (Nemo) image on the
 * iPod (/mnt/ipod/Sailfish/sailfish.sqfs, put there by sfos-extra) the
 * same way the Android tile starts Android: it writes the path to
 * /tmp/android.go, PID 1 (android/tile/init) stops Linux's programs and
 * runs stage 1 (android/rootfs/init): the image is mounted read-only from
 * the iPod and every write stays in RAM. Nothing is written to the iPod.
 * Home goes back to the launcher. From Sailfish, the way back is holding
 * Home for 2 s (the kernel restarts the iPod, buttons.c).
 */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>

#include "ui.h"

#define C_BG   0xff0b1a24u
#define C_BAR  0xff12303eu
#define C_TEXT 0xffe6edf3u
#define C_DIM  0xff8fb0bcu
#define C_GO   0xff5fd3c8u	/* the home screen's accent */
#define IMG    "Sailfish/sailfish.sqfs"

static long mb = -1;
static char msg[80];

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

#define GO_X 292
#define GO_Y 190

static void draw(int starting)
{
	char line[96];

	ui_rect(0, 0, VW, VH, C_BG);
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, "Sailfish (Nemo)", 1, C_GO, 0);
	snprintf(line, sizeof(line), "%ld MB free  Hold Power 1 s: back", mem_mb());
	ui_text(VW - 8 - ui_text_w(line, 1), 8, line, 1, C_DIM, 0);
	if (starting) {
		ui_text_c(VW / 2, 60, "Sailfish (Nemo)", 2, C_TEXT);
		ui_text_c(VW / 2, 92, "Starting. Turn the iPod upright:", 1, C_TEXT);
		ui_text_c(VW / 2, 104, "the home screen is portrait.", 1, C_TEXT);
		ui_text_c(VW / 2, 128, "Home: home screen  Power: close app", 1, C_DIM);
		ui_text_c(VW / 2, 140, "Swipe up on the home screen: apps", 1, C_DIM);
		ui_text_c(VW / 2, 164, "Hold Home 2 s: back to the iPod.", 1, C_GO);
		ui_text_c(VW / 2, 176, "Nothing is written to the iPod.", 1, C_DIM);
		ui_flush();
		return;
	}
	if (mb < 0) {
		ui_text_c(VW / 2, 70, "No Sailfish image on the iPod.", 1, C_TEXT);
		ui_text_c(VW / 2, 86, "Put sailfish.sqfs in the iPod's", 1, C_DIM);
		ui_text_c(VW / 2, 98, "Sailfish folder (sfos-extra,", 1, C_DIM);
		ui_text_c(VW / 2, 110, "SUNDAY_RUNBOOK.md Part 8).", 1, C_DIM);
	} else {
		ui_text(16, 34, "Sailfish OS's open parts, rebuilt for the", 1, C_TEXT, 0);
		ui_text(16, 46, "nano: the lipstick compositor (Nemo Mobile),", 1, C_TEXT, 0);
		ui_text(16, 58, "Qt 5.15, Sailfish's open libraries, a small", 1, C_TEXT, 0);
		ui_text(16, 70, "home screen and a few apps.", 1, C_TEXT, 0);
		ui_text(16, 88, "Not in it: Jolla's closed Silica UI,", 1, C_DIM, 0);
		ui_text(16, 100, "Sailfish home and apps (they need NEON).", 1, C_DIM, 0);
		snprintf(line, sizeof(line), "Image: %s, %ld MB", IMG, mb);
		ui_text(16, 118, line, 1, C_DIM, 0);
		ui_text(16, 130, "Home screen in about 20 s (emulator).", 1, C_DIM, 0);
		ui_round(GO_X, GO_Y, 132, 40, 8, C_GO);
		ui_text_c(GO_X + 66, GO_Y + 16, "Start", 2, 0xff0b1a24u);
		ui_text(8, GO_Y + 4, "Back to the iPod from", 1, C_DIM, 0);
		ui_text(8, GO_Y + 16, "Sailfish: hold Home 2 s.", 1, C_DIM, 0);
		ui_text(8, GO_Y + 28, "Writes stay in RAM.", 1, C_DIM, 0);
	}
	if (msg[0])
		ui_text(8, GO_Y - 16, msg, 1, 0xffff8080u, 0);
	ui_flush();
}

static int start(void)
{
	FILE *f = fopen("/tmp/android.go.new", "w");

	if (!f)
		return -1;
	fprintf(f, "%s\n", IMG);
	fclose(f);
	printf("sailfish: start %s\n", IMG);
	fflush(stdout);
	return rename("/tmp/android.go.new", "/tmp/android.go");
}

int main(void)
{
	struct ui_touch t = { 0 };
	struct stat st;
	int ts, bt, tty, down_on = 0;
	unsigned long last;

	if (ui_open() < 0 || (ts = ui_input("touch")) < 0) {
		fprintf(stderr, "sailfish: no screen or touch\n");
		return 1;
	}
	bt = ui_input("buttons");
	tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
	if (tty >= 0)
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	if (!stat("/mnt/ipod/" IMG, &st) && S_ISREG(st.st_mode))
		mb = (long)(st.st_size >> 20);
	if (access("/bin/android-boot", X_OK))
		snprintf(msg, sizeof(msg), "This linux.bin cannot start images.");
	printf("sailfish: image %s\n", mb < 0 ? "missing" : "found");
	fflush(stdout);
	draw(0);
	last = ui_ms();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		struct input_event e;
		int tap = 0;

		poll(p, bt >= 0 ? 2 : 1, 1000);
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (e.type == EV_KEY && e.value == 1 && e.code == KEY_HOME) {
				printf("sailfish: back\n");
				return 0;
			}
		while (read(ts, &e, sizeof(e)) == sizeof(e)) {
			int in;

			if (!ui_touch_event(&t, &e))
				continue;
			in = mb >= 0 && t.x >= GO_X && t.x < GO_X + 132 && t.y >= GO_Y && t.y < GO_Y + 40;
			if (t.down && !t.was)
				down_on = in;
			else if (!t.down && t.was && in && down_on)
				tap = 1;
			t.was = t.down;
		}
		if (tap && !msg[0]) {
			draw(1);
			if (start() == 0)
				for (;;)
					pause();	/* PID 1 stops every program now */
			snprintf(msg, sizeof(msg), "Could not start (%s).", strerror(errno));
			draw(0);
		} else if (ui_ms() - last >= 2000) {
			draw(0);
			last = ui_ms();
		}
	}
}
