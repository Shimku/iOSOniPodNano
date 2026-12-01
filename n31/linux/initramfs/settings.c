// SPDX-License-Identifier: GPL-2.0
/*
 * settings: the Settings tile. Two settings, both off at every start:
 *   - the USB serial console (usbserial on/off), its status line is
 *     "usbserial status", read again every second;
 *   - Bluetooth headphones ("bt"): the switch turns it on or off, Scan
 *     looks for devices for 8 s, a tap on a found device pairs with it and
 *     connects (or connects / disconnects a paired one). Up to three devices
 *     are listed, connected and paired ones first.
 * Home goes back.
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

/* runs "PROG ARG", keeps its last line of output in out and logs the
 * output; the once-a-second "status" polls are logged only on a change,
 * so they do not flood the console (where tests and the USB log read) */
static int run(const char *prog, const char *arg, char *out, size_t n)
{
	char cmd[96], l[128], old[128];
	int quiet = !strcmp(arg, "status");
	FILE *p;
	int st;

	snprintf(old, sizeof(old), "%s", out);

	snprintf(cmd, sizeof(cmd), "%s %s 2>&1", prog, arg);
	p = popen(cmd, "r");
	if (!p) {
		snprintf(out, n, "%s: %s", prog, strerror(errno));
		return -1;
	}
	out[0] = 0;
	while (fgets(l, sizeof(l), p)) {
		l[strcspn(l, "\r\n")] = 0;
		if (l[0]) {
			snprintf(out, n, "%.*s", (int)n - 1, l);
			if (!quiet)
				printf("settings: %s\n", l);
		}
	}
	if (quiet && strcmp(old, out))
		printf("settings: %s\n", out);
	st = pclose(p);
	fflush(stdout);
	return st;
}

static int usbserial(const char *arg, char *out, size_t n)
{
	return run("usbserial", arg, out, n);
}

/* ---- Bluetooth ---- */
#define BT_SW_Y 108
#define SCAN_X 244
#define SCAN_W 80
#define ROW_Y 150
#define ROW_H 22
#define ROWS 3

struct btdev {
	char addr[18], name[40];
	int paired, connected;
};
static struct btdev devs[ROWS];
static int ndevs;
static char bt_status[96] = "", bt_note[96] = "";

static int bt_is_on(void)
{
	return !strncmp(bt_status, "bt: on", 6);
}

static void bt_devices(void)
{
	struct btdev all[16];
	char l[160];
	FILE *p;
	int n = 0, i, k;

	ndevs = 0;
	if (!bt_is_on() || !(p = popen("bt devices 2>/dev/null", "r")))
		return;
	while (n < 16 && fgets(l, sizeof(l), p)) {
		char *a = strtok(l, "|\r\n"), *nm = strtok(NULL, "|\r\n"), *pa = strtok(NULL, "|\r\n"),
		     *c = strtok(NULL, "|\r\n");

		if (!a || !c || strlen(a) != 17)
			continue;
		snprintf(all[n].addr, sizeof(all[n].addr), "%s", a);
		snprintf(all[n].name, sizeof(all[n].name), "%s", nm && strcmp(nm, "") ? nm : a);
		all[n].paired = pa && !strcmp(pa, "paired");
		all[n].connected = !strcmp(c, "connected");
		n++;
	}
	pclose(p);
	/* connected first, then paired, then the rest */
	for (k = 2; k >= 0; k--)
		for (i = 0; i < n && ndevs < ROWS; i++)
			if (all[i].connected + all[i].paired == k)
				devs[ndevs++] = all[i];
}

static void bt_refresh(void)
{
	run("bt", "status", bt_status, sizeof(bt_status));
	bt_devices();
}

static int is_on(void)
{
	return !strncmp(status, "usbserial: on", 13);
}

static void sw(int x, int y, int on, int busy)
{
	ui_round(x, y, SW_W, SW_H, SW_H / 2, busy ? C_DIM : (on ? C_ON : C_OFF));
	ui_round(on ? x + SW_W - SW_H + 4 : x + 4, y + 4, SW_H - 8, SW_H - 8, (SW_H - 8) / 2,
		 0xffffffffu);
}

/* busy: 0, or which control is working (1 USB, 2 Bluetooth) */
static void draw(int busy)
{
	int on = is_on(), bon = bt_is_on();
	const char *s = status[0] ? status + 11 : "?";
	const char *bs = bt_status[0] ? bt_status + 4 : "off";

	if (paused)
		return;
	ui_rect(0, 0, VW, VH, C_BG);
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, "Settings", 1, C_TEXT, 0);
	ui_text(VW - 8 - ui_text_w("Hold Power 1 s: back", 1), 8, "Hold Power 1 s: back", 1, C_DIM, 0);

	/* USB serial console */
	ui_round(8, 30, VW - 16, 68, 10, C_CARD);
	ui_text(20, 40, "USB serial console", 2, C_TEXT, 0);
	ui_text(20, 62, s, 1, on ? C_ON : C_DIM, 300);
	ui_text(20, 78, "Dock cable: serial port on the Mac.", 1, C_DIM, 300);
	sw(SW_X, SW_Y, on, busy == 1);
	ui_text_c(SW_X + SW_W / 2, SW_Y + SW_H + 6, busy == 1 ? "wait" : (on ? "On" : "Off"), 1, C_TEXT);

	/* Bluetooth headphones */
	ui_round(8, 102, VW - 16, 120, 10, C_CARD);
	ui_text(20, 110, "Bluetooth", 2, C_TEXT, 0);
	ui_text(20, 132, busy == 2 ? "working..." : bs, 1, bon ? C_ON : C_DIM, SCAN_X - 28);
	sw(SW_X, BT_SW_Y, bon, busy == 2);
	if (bon) {
		ui_round(SCAN_X, BT_SW_Y, SCAN_W, SW_H, 8, busy == 2 ? C_DIM : C_OFF);
		ui_text_c(SCAN_X + SCAN_W / 2, BT_SW_Y + 14, "Scan", 1, C_TEXT);
		for (int i = 0; i < ndevs; i++) {
			const char *act = devs[i].connected ? "Disconnect" : (devs[i].paired ? "Connect" : "Pair");
			int y = ROW_Y + i * (ROW_H + 1);

			ui_round(16, y, VW - 32, ROW_H, 6, devs[i].connected ? 0xff1f3a2au : C_BAR);
			/* name (up to 16 characters), address, action: 8 px each,
			 * so "Disconnect" (80 px) never overlaps the address */
			ui_text(24, y + 7, devs[i].name, 1, C_TEXT, 128);
			ui_text(160, y + 7, devs[i].addr, 1, C_DIM, 0);
			ui_text(VW - 24 - ui_text_w(act, 1), y + 7, act, 1, devs[i].connected ? C_ON : C_NOTE, 0);
		}
		if (!ndevs)
			ui_text(24, ROW_Y + 7, "Tap Scan, with the headphones in pairing mode.", 1, C_DIM, 0);
	} else {
		ui_text(20, 150, "Headphones: Music, Doom and Rockbox play there", 1, C_DIM, 392);
		ui_text(20, 162, "while connected. Same -20 dB volume ceiling.", 1, C_DIM, 392);
		ui_text(20, 174, "Pairings are kept in RAM only (gone at restart).", 1, C_DIM, 392);
		ui_text(20, 186, "Untested on a real iPod.", 1, C_DIM, 300);
	}
	if (bt_note[0] || note[0]) {
		const char *n = bt_note[0] ? bt_note : note;

		if (!strncmp(n, "usbserial: ", 11))
			n += 11;
		else if (!strncmp(n, "bt: ", 4))
			n += 4;
		ui_text(12, VH - 14, n, 1, C_NOTE, VW - 24);
	}
	ui_flush();
}

/* what a tap at x, y hits: 0 nothing, 1 USB switch, 2 Bluetooth switch,
 * 3 Scan, 4.. device rows */
static int hit(int x, int y)
{
	if (x >= SW_X - 16 && x < SW_X + SW_W + 16 && y >= SW_Y - 12 && y < SW_Y + SW_H + 14)
		return 1;
	if (x >= SW_X - 8 && x < SW_X + SW_W + 16 && y >= BT_SW_Y - 4 && y < BT_SW_Y + SW_H + 4)
		return 2;
	if (!bt_is_on())
		return 0;
	if (x >= SCAN_X && x < SCAN_X + SCAN_W && y >= BT_SW_Y - 4 && y < BT_SW_Y + SW_H + 4)
		return 3;
	for (int i = 0; i < ndevs; i++) {
		int ry = ROW_Y + i * (ROW_H + 1);

		if (x >= 16 && x < VW - 16 && y >= ry && y < ry + ROW_H)
			return 4 + i;
	}
	return 0;
}

static void bt_action(int what)
{
	char arg[64];

	bt_note[0] = note[0] = 0;
	if (what == 2) {
		run("bt", bt_is_on() ? "off" : "on", bt_note, sizeof(bt_note));
	} else if (what == 3) {
		run("bt", "scan 8", bt_note, sizeof(bt_note));
	} else {
		struct btdev *d = &devs[what - 4];

		snprintf(arg, sizeof(arg), "%s %s",
			 d->connected ? "disconnect" : (d->paired ? "connect" : "pair"), d->addr);
		run("bt", arg, bt_note, sizeof(bt_note));
	}
	bt_refresh();
}

int main(void)
{
	struct ui_touch t = { 0 };
	unsigned long last;
	int ts, bt, tty, down_on = 0, ticks = 0;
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
	bt_refresh();
	printf("settings: ready\n");
	fflush(stdout);
	draw(0);
	last = ui_ms();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		struct input_event e;
		int tap = 0;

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
			in = hit(t.x, t.y);
			if (t.down && !t.was)
				down_on = in;
			else if (!t.down && t.was && down_on && in == down_on)
				tap = in;
			t.was = t.down;
		}
		if (paused)
			continue;
		if (tap == 1) {
			draw(1);
			bt_note[0] = 0;
			usbserial(is_on() ? "off" : "on", note, sizeof(note));
			usbserial("status", status, sizeof(status));
			ui_drain(ts);
			t.was = t.down = 0;
			draw(0);
			last = ui_ms();
		} else if (tap >= 2) {
			draw(2);
			bt_action(tap);
			ui_drain(ts);
			t.was = t.down = 0;
			draw(0);
			last = ui_ms();
		} else if (ui_ms() - last >= 1000) {
			usbserial("status", status, sizeof(status));
			if (++ticks % 3 == 0 || bt_is_on())
				bt_refresh();
			draw(0);
			last = ui_ms();
		}
	}
}
