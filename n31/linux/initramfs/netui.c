// SPDX-License-Identifier: GPL-2.0
/*
 * netui: the Network tile. USB ethernet over the dock cable, and a
 * Bluetooth PAN client for a phone's Bluetooth tether. Pairings and
 * leases live in RAM; nothing is written to the iPod's flash.
 * Home goes back to the launcher.
 */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ui.h"

#define C_BG   0xff0d1117u
#define C_BAR  0xff161b22u
#define C_CARD 0xff21262du
#define C_TEXT 0xffe6edf3u
#define C_DIM  0xff8b949eu
#define C_ON   0xff3fb950u
#define C_OFF  0xff6e7681u
#define C_NOTE 0xffe3b341u

#define SW_X  330
#define SW_W  72
#define SW_H  32
#define USB_SW_Y  36
#define BT_SW_Y   80
#define SCAN_X    244
#define SCAN_W    80
#define ROW_Y     128
#define ROW_H     22
#define ROWS      3

static volatile sig_atomic_t paused, resumed;
static char usb_st[96], bt_st[96], net_st[96], note[128];
static int down_on;

struct dev {
	char addr[24], name[32];
	int paired, connected, nap;
};
static struct dev devs[ROWS];
static int ndevs;

static void on_sig(int s)
{
	if (s == SIGUSR1)
		paused = 1;
	else {
		paused = 0;
		resumed = 1;
	}
}

static void run(const char *cmd, const char *arg, char *out, size_t n)
{
	char line[256];
	FILE *f;

	snprintf(line, sizeof(line), "%s %s 2>&1", cmd, arg ? arg : "");
	out[0] = 0;
	if (!(f = popen(line, "r")))
		return;
	if (fgets(out, n, f)) {
		size_t L = strlen(out);
		if (L && out[L - 1] == '\n')
			out[L - 1] = 0;
	}
	pclose(f);
}

static int usb_on(void) { return !strncmp(usb_st, "usbnet: on", 10); }
static int bt_on(void) { return !strncmp(bt_st, "bt: on", 6); }

static void load_devs(void)
{
	FILE *f;
	char line[160];
	int n = 0;
	struct dev all[16];

	ndevs = 0;
	if (!bt_on() || !(f = popen("bt devices 2>/dev/null", "r")))
		return;
	while (fgets(line, sizeof(line), f) && n < 16) {
		char *a, *nm, *pa, *co, *nap, *sp;
		if ((sp = strchr(line, '\n')))
			*sp = 0;
		a = line;
		nm = strchr(a, '|'); if (!nm) continue; *nm++ = 0;
		pa = strchr(nm, '|'); if (!pa) continue; *pa++ = 0;
		co = strchr(pa, '|'); if (!co) continue; *co++ = 0;
		nap = strchr(co, '|');
		if (nap) { *nap++ = 0; } else nap = "";
		memset(&all[n], 0, sizeof(all[n]));
		snprintf(all[n].addr, sizeof(all[n].addr), "%s", a);
		snprintf(all[n].name, sizeof(all[n].name), "%s", nm[0] ? nm : a);
		all[n].paired = !strcmp(pa, "paired");
		all[n].connected = !strcmp(co, "connected");
		all[n].nap = !strcmp(nap, "nap");
		n++;
	}
	pclose(f);
	/* connected first, then NAP-capable, then paired, then the rest */
	for (int k = 3; k >= 0 && ndevs < ROWS; k--)
		for (int i = 0; i < n && ndevs < ROWS; i++) {
			int score = all[i].connected + all[i].nap + all[i].paired;
			if (score == k)
				devs[ndevs++] = all[i];
		}
}

static void refresh(void)
{
	run("usbnet", "status", usb_st, sizeof(usb_st));
	run("bt", "status", bt_st, sizeof(bt_st));
	run("bt", "netstatus", net_st, sizeof(net_st));
	load_devs();
}

static void sw(int x, int y, int on, int busy)
{
	ui_round(x, y, SW_W, SW_H, SW_H / 2, busy ? C_DIM : (on ? C_ON : C_OFF));
	ui_round(on ? x + SW_W - SW_H + 4 : x + 4, y + 4, SW_H - 8, SW_H - 8,
		 (SW_H - 8) / 2, 0xffffffffu);
}

static void ip_line(char *out, size_t n)
{
	FILE *f = popen("ip -o -4 addr show 2>/dev/null | awk '{print $2, $4}'", "r");
	char line[80], acc[96] = "";

	out[0] = 0;
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		size_t L = strlen(line);
		if (L && line[L - 1] == '\n')
			line[L - 1] = 0;
		if (!strncmp(line, "lo ", 3))
			continue;
		if (acc[0])
			strncat(acc, "  ", sizeof(acc) - strlen(acc) - 1);
		strncat(acc, line, sizeof(acc) - strlen(acc) - 1);
	}
	pclose(f);
	snprintf(out, n, "%s", acc[0] ? acc : "no address yet");
}

static void draw(int busy)
{
	char ips[96];
	int uon = usb_on(), bon = bt_on();
	const char *us = usb_st[0] ? usb_st + 8 : "off";
	const char *bs = bt_st[0] ? bt_st + 4 : "off";

	if (paused)
		return;
	ip_line(ips, sizeof(ips));
	ui_rect(0, 0, VW, VH, C_BG);
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, "Network", 1, C_TEXT, 0);
	ui_text(VW - 8 - ui_text_w("Home: back", 1), 8, "Home: back", 1, C_DIM, 0);

	ui_round(8, 30, VW - 16, 44, 8, C_CARD);
	ui_text(20, 36, "USB network", 2, C_TEXT, 0);
	ui_text(20, 54, busy == 1 ? "working..." : us, 1, uon ? C_ON : C_DIM, SW_X - 28);
	sw(SW_X, USB_SW_Y, uon, busy == 1);

	ui_round(8, 78, VW - 16, 144, 8, C_CARD);
	ui_text(20, 84, "Bluetooth tether", 2, C_TEXT, 0);
	ui_text(20, 104, busy == 2 ? "working..." : bs, 1, bon ? C_ON : C_DIM, SCAN_X - 28);
	sw(SW_X, BT_SW_Y, bon, busy == 2);
	if (bon) {
		ui_round(SCAN_X, BT_SW_Y, SCAN_W, SW_H, 8, busy == 2 ? C_DIM : C_OFF);
		ui_text_c(SCAN_X + SCAN_W / 2, BT_SW_Y + 14, "Scan", 1, C_TEXT);
		for (int i = 0; i < ndevs; i++) {
			const char *act = devs[i].connected && !strncmp(net_st, "internet via", 12)
				&& strstr(net_st, devs[i].addr) ? "Drop net"
				: "Internet";
			int y = ROW_Y + i * (ROW_H + 1);

			ui_round(16, y, VW - 32, ROW_H, 6,
				 strstr(net_st, devs[i].addr) ? 0xff1f3a2au : C_BAR);
			ui_text(24, y + 7, devs[i].name, 1, C_TEXT, 128);
			ui_text(160, y + 7, devs[i].addr, 1, C_DIM, 0);
			ui_text(VW - 24 - ui_text_w(act, 1), y + 7, act, 1, C_NOTE, 0);
		}
		if (!ndevs)
			ui_text(24, ROW_Y + 7, "Phone: turn on Bluetooth tethering, then Scan.", 1, C_DIM, 0);
	} else {
		ui_text(20, 118, "A phone can share its internet over Bluetooth.", 1, C_DIM, 392);
		ui_text(20, 132, "macOS 13 cannot: use the USB network switch", 1, C_DIM, 392);
		ui_text(20, 146, "and the dock cable instead (or a phone).", 1, C_DIM, 392);
		ui_text(20, 160, "Pairings and leases stay in RAM only.", 1, C_DIM, 392);
		ui_text(20, 174, "Untested on a real iPod.", 1, C_DIM, 392);
	}

	ui_text(12, VH - 28, ips, 1, uon || strstr(net_st, "internet") ? C_ON : C_DIM, VW - 24);
	if (note[0]) {
		const char *n = note;
		if (!strncmp(n, "usbnet: ", 8)) n += 8;
		else if (!strncmp(n, "bt: ", 4)) n += 4;
		else if (!strncmp(n, "usbgadget: ", 11)) n += 11;
		ui_text(12, VH - 14, n, 1, C_NOTE, VW - 24);
	} else if (!strncmp(net_st, "internet via", 12))
		ui_text(12, VH - 14, net_st, 1, C_ON, VW - 24);
	ui_flush();
}

/* 0 nothing, 1 USB switch, 2 BT switch, 3 Scan, 4.. device Internet */
static int hit(int x, int y)
{
	if (x >= SW_X - 8 && x < SW_X + SW_W + 16 && y >= USB_SW_Y - 4 && y < USB_SW_Y + SW_H + 4)
		return 1;
	if (x >= SW_X - 8 && x < SW_X + SW_W + 16 && y >= BT_SW_Y - 4 && y < BT_SW_Y + SW_H + 4)
		return 2;
	if (!bt_on())
		return 0;
	if (x >= SCAN_X && x < SCAN_X + SCAN_W && y >= BT_SW_Y - 4 && y < BT_SW_Y + SW_H + 4)
		return 3;
	for (int i = 0; i < ndevs; i++) {
		int ry = ROW_Y + i * (ROW_H + 1);
		if (y >= ry && y < ry + ROW_H && x >= 16 && x < VW - 16)
			return 4 + i;
	}
	return 0;
}

static void action(int what)
{
	char arg[80];

	note[0] = 0;
	if (what == 1)
		run("usbnet", usb_on() ? "off" : "on", note, sizeof(note));
	else if (what == 2)
		run("bt", bt_on() ? "off" : "on", note, sizeof(note));
	else if (what == 3)
		run("bt", "scan 8", note, sizeof(note));
	else if (what >= 4 && what - 4 < ndevs) {
		struct dev *d = &devs[what - 4];
		int up = net_st[0] && strstr(net_st, d->addr);
		snprintf(arg, sizeof(arg), "%s %s", up ? "unnap" : "nap", up ? "" : d->addr);
		run("bt", arg, note, sizeof(note));
	}
	refresh();
}

int main(void)
{
	struct ui_touch t = { 0 };
	unsigned long last = 0;
	int ts, bt, tty;

	if (ui_open() < 0 || (ts = ui_input("touch")) < 0) {
		fprintf(stderr, "netui: no screen or touch\n");
		return 1;
	}
	bt = ui_input("buttons");
	tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
	if (tty >= 0)
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	signal(SIGUSR1, on_sig);
	signal(SIGUSR2, on_sig);
	{
		FILE *f = fopen("/tmp/term.pid", "w");
		if (f) {
			fprintf(f, "%d\n", getpid());
			fclose(f);
		}
	}
	refresh();
	printf("netui: ready\n");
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
				printf("netui: back\n");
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
		if (tap) {
			draw(tap <= 2 ? tap : 2);
			action(tap);
			ui_drain(ts);
			t.was = t.down = 0;
			draw(0);
			last = ui_ms();
		} else if (ui_ms() - last >= 1000) {
			refresh();
			draw(0);
			last = ui_ms();
		}
	}
}
