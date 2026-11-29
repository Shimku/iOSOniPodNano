// SPDX-License-Identifier: GPL-2.0
/*
 * settings: the Settings tile. One setting for now: the USB serial
 * console (usbserial on/off), off at every start. Tap the switch to turn
 * it on or off; Home goes back. The status line is "usbserial status",
 * read again every second.
 */
#include <errno.h>
#include <poll.h>
#include <signal.h>

#include "ui.h"

#define C_BG     0xff0d1117u
#define C_BAR    0xff161b22u
#define C_CARD   0xff1c2430u
#define C_TEXT   0xffe6edf3u
#define C_DIM    0xff8b949eu
#define C_ON     0xff2ea043u
#define C_OFF    0xff484f58u
#define C_NOTE   0xffffd040u

/* the switch */
#define SW_X 336
#define SW_Y 44
#define SW_W 80
#define SW_H 36

static volatile sig_atomic_t paused, resumed;
static char status[96] = "", note[96] = "";

static void on_sig(int s)
{
	if (s == SIGUSR1)
		paused = 1;
	else {
		paused = 0;
		resumed = 1;
	}
}

/* runs "usbserial ARG", keeps its last line of output in out */
static int usbserial(const char *arg, char *out, size_t n)
{
	char cmd[64], l[128];
	FILE *p;
	int st;

	snprintf(cmd, sizeof(cmd), "usbserial %s 2>&1", arg);
	p = popen(cmd, "r");
	if (!p) {
		snprintf(out, n, "usbserial: %s", strerror(errno));
		return -1;
	}
	out[0] = 0;
	while (fgets(l, sizeof(l), p)) {
		l[strcspn(l, "\r\n")] = 0;
		if (l[0]) {
			snprintf(out, n, "%.*s", (int)n - 1, l);
			printf("settings: %s\n", l);
		}
	}
	st = pclose(p);
	fflush(stdout);
	return st;
}

static int is_on(void)
{
	return !strncmp(status, "usbserial: on", 13);
}

static void draw(int busy)
{
	static const char *const help[] = {
		"Off at every start. When on, the dock cable to",
		"a Mac gives it a serial port showing the kernel",
		"log (/dev/cu.usbmodem...). Type shell and Return",
		"there for a shell. Never the iPod's storage.",
		"On the Mac, nano-usb-log.sh saves the log.",
		"Untested on a real iPod: if the Mac sees nothing,",
		"turn it off and send back the status line.",
	};
	int on = is_on();
	const char *s = status[0] ? status + 11 : "?";

	if (paused)
		return;
	ui_rect(0, 0, VW, VH, C_BG);
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, "Settings", 1, C_TEXT, 0);
	ui_text(VW - 8 - ui_text_w("Home: back", 1), 8, "Home: back", 1, C_DIM, 0);

	ui_round(8, 32, VW - 16, 80, 10, C_CARD);
	ui_text(20, 44, "USB serial", 2, C_TEXT, 0);
	ui_text(20, 64, "console", 2, C_TEXT, 0);
	ui_text(20, 92, s, 1, on ? C_ON : C_DIM, 300);
	ui_round(SW_X, SW_Y, SW_W, SW_H, SW_H / 2, busy ? C_DIM : (on ? C_ON : C_OFF));
	ui_round(on ? SW_X + SW_W - SW_H + 4 : SW_X + 4, SW_Y + 4, SW_H - 8, SW_H - 8,
		 (SW_H - 8) / 2, 0xffffffffu);
	ui_text_c(SW_X + SW_W / 2, SW_Y + SW_H + 8, busy ? "wait" : (on ? "On" : "Off"), 1, C_TEXT);

	for (int i = 0; i < (int)(sizeof(help) / sizeof(help[0])); i++)
		ui_text(12, 120 + i * 12, help[i], 1, C_DIM, VW - 24);
	if (note[0])
		ui_text(12, VH - 14, strncmp(note, "usbserial: ", 11) ? note : note + 11, 1, C_NOTE,
			VW - 24);
	ui_flush();
}

int main(void)
{
	struct ui_touch t = { 0 };
	unsigned long last;
	int ts, bt, tty, down_on_switch = 0;
	FILE *f;

	if (ui_open() < 0 || (ts = ui_input("touch")) < 0) {
		fprintf(stderr, "settings: no screen or touch\n");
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
	usbserial("status", status, sizeof(status));
	printf("settings: ready\n");
	fflush(stdout);
	draw(0);
	last = ui_ms();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		struct input_event e;
		int toggle = 0;

		poll(p, bt >= 0 ? 2 : 1, 1000);
		if (resumed) {
			resumed = 0;
			ui_drain(ts);
			ui_drain(bt);
			draw(0);
			continue;
		}
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (!paused && e.type == EV_KEY && e.value == 1 && e.code == KEY_HOME) {
				printf("settings: back\n");
				return 0;
			}
		while (read(ts, &e, sizeof(e)) == sizeof(e)) {
			int in;

			if (!ui_touch_event(&t, &e) || paused)
				continue;
			in = t.x >= SW_X - 16 && t.x < SW_X + SW_W + 16 && t.y >= SW_Y - 16 &&
			     t.y < SW_Y + SW_H + 24;
			if (t.down && !t.was)
				down_on_switch = in;
			else if (!t.down && t.was && down_on_switch && in)
				toggle = 1;
			t.was = t.down;
		}
		if (paused)
			continue;
		if (toggle) {
			draw(1);
			usbserial(is_on() ? "off" : "on", note, sizeof(note));
			usbserial("status", status, sizeof(status));
			ui_drain(ts);
			t.was = t.down = 0;
			draw(0);
			last = ui_ms();
		} else if (ui_ms() - last >= 1000) {
			usbserial("status", status, sizeof(status));
			draw(0);
			last = ui_ms();
		}
	}
}
