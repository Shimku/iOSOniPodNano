// SPDX-License-Identifier: GPL-2.0
/*
 * launcher: the home screen of Linux on the iPod nano. Held sideways
 * (Home on the right), ten tiles in four rows: Shell, Story, Doom /
 * Music, Paint, Chat / Quake, ScummVM, GBA / Settings.
 * A tap opens one; each comes back here when it ends, and holding Power
 * for 1 second closes any of them (run()):
 *   Shell  term, the on-screen shell (Home goes back)
 *   Story  term running story (Play or Home goes back)
 *   Doom   doom (quit from its menu)
 *   Music  music (Home goes back)
 *   Paint  paint (Power goes back)
 *   Chat   term running llm (Home goes back)
 *   Quake  quake (quit from its menu)
 *   ScummVM  scummvm (quit from ScummVM's menu: Power)
 *   GBA    gba, the Game Boy Advance (Quit in its menu: Power)
 *   Settings  settings: the USB serial console switch (Home goes back)
 *   Android   android (android-extra's linux.bin only, built with
 *             -DANDROID_TILE: android/tile/android.c; Home goes back)
 *   Sailfish  sailfish (sfos-extra's linux.bin only, built with
 *             -DSAILFISH_TILE: sailfish/tile/sailfish.c; Home goes back)
 * The top line shows the time since start, free memory, the headphone
 * level and whether the iPod's files are there.
 * Like term, it stops drawing on SIGUSR1 and draws again on SIGUSR2
 * (/tmp/term.pid), so doom and paint started from the serial shell can
 * use the screen.
 */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include "ui.h"
#include "nanosnd.h"

#define C_BG     0xff0d1117u
#define C_BAR    0xff161b22u
#define C_TEXT   0xffe6edf3u
#define C_DIM    0xff8b949eu

struct tile {
	const char *name, *hint;
	uint32_t colour;
	const char *const argv[6];
};

static const struct tile tiles[] = {
	{ "Shell", "commands", 0xff2d6a4fu, { "term", NULL } },
	{ "Story", "tiny stories", 0xff5a4fcfu,
	  { "term", "sh", "-c", "story; printf '\\nPlay, back key or hold Power 1 s: back\\n'; read x", NULL } },
	{ "Doom", "Freedoom", 0xffb02e26u, { "doom", NULL } },
	{ "Music", "iPod songs", 0xffd9480fu, { "music", NULL } },
	{ "Paint", "draw", 0xff1f6feb, { "paint", NULL } },
	{ "Chat", "questions + stories", 0xff0f7b6cu, { "term", "llm", NULL } },
	{ "Quake", "LibreQuake", 0xff7a4a1eu, { "quake", NULL } },
	{ "ScummVM", "adventures", 0xff2c5d8au, { "scummvm", NULL } },
	{ "GBA", "Game Boy Adv.", 0xff6a3fa0u, { "gba", NULL } },
	{ "Settings", "USB, Bluetooth", 0xff57606au, { "settings", NULL } },
#ifdef ANDROID_TILE
	{ "Android", "from the iPod", 0xff2f7d4fu, { "android", NULL } },
#endif
#ifdef SAILFISH_TILE
#ifndef ANDROID_TILE
#error "the Sailfish tile is tile 11: build with -DANDROID_TILE too"
#endif
	{ "Sailfish", "Nemo, portrait", 0xff12606au, { "sailfish", NULL } },
#endif
};
#define NT (int)(sizeof(tiles) / sizeof(tiles[0]))

static volatile sig_atomic_t paused, resumed;
static int pressed = -1;

static void on_sig(int s)
{
	if (s == SIGUSR1)
		paused = 1;
	else {
		paused = 0;
		resumed = 1;
	}
}

static void own_screen(void)
{
	FILE *f = fopen("/tmp/term.pid", "w");

	if (f) {
		fprintf(f, "%d\n", getpid());
		fclose(f);
	}
}

/* tiles: four rows of three ("Settings", the longest name, is 128 px at
 * 16 px a letter), between the top bar and the line at the bottom */
#define TW 134
#define TH 48
static void tile_box(int i, int *x, int *y, int *w, int *h)
{
	*w = TW;
	*h = TH;
	*x = 8 + (i % 3) * (TW + 7);
	*y = 26 + (i / 3) * (TH + 2);
}

static int tile_at(int x, int y)
{
	for (int i = 0; i < NT; i++) {
		int tx, ty, w, h;

		tile_box(i, &tx, &ty, &w, &h);
		if (x >= tx && x < tx + w && y >= ty && y < ty + h)
			return i;
	}
	return -1;
}

/* simple pictures, drawn with rectangles (at half size: H()) */
#define H(v) ((v) / 2)
#define HS(v) ((v) / 2 > 0 ? (v) / 2 : 1)
static void icon(int i, int cx, int cy)
{
	uint32_t w = 0xffffffffu;

	switch (i) {
	case 0:		/* > _ */
		for (int k = 0; k < 8; k++) {
			ui_rect(cx + H(-22 + k * 2), cy + H(-12 + k * 2), HS(4), HS(4), w);
			ui_rect(cx + H(-22 + k * 2), cy + H(12 - k * 2), HS(4), HS(4), w);
		}
		ui_rect(cx + H(2), cy + H(10), HS(20), HS(4), w);
		break;
	case 1:		/* a page with lines */
		ui_rect(cx + H(-16), cy + H(-18), HS(32), HS(36), w);
		for (int k = 0; k < 4; k++)
			ui_rect(cx + H(-11), cy + H(-11 + k * 7), HS(k == 3 ? 12 : 22), HS(3), tiles[1].colour);
		break;
	case 2:		/* crosshair */
		ui_round(cx + H(-16), cy + H(-16), HS(32), HS(32), HS(16), w);
		ui_round(cx + H(-12), cy + H(-12), HS(24), HS(24), HS(12), tiles[2].colour);
		ui_rect(cx + H(-20), cy + H(-2), HS(40), HS(4), w);
		ui_rect(cx + H(-2), cy + H(-20), HS(4), HS(40), w);
		break;
	case 3:		/* two notes */
		ui_round(cx + H(-18), cy + H(6), HS(14), HS(10), HS(5), w);
		ui_round(cx + H(6), cy + H(2), HS(14), HS(10), HS(5), w);
		ui_rect(cx + H(-7), cy + H(-16), HS(3), HS(26), w);
		ui_rect(cx + H(17), cy + H(-20), HS(3), HS(26), w);
		ui_rect(cx + H(-7), cy + H(-20), HS(27), HS(5), w);
		break;
	case 4:		/* dots of colour */
		ui_round(cx + H(-18), cy + H(-8), HS(12), HS(12), HS(6), 0xffffd040u);
		ui_round(cx + H(-4), cy + H(-16), HS(12), HS(12), HS(6), 0xff40d0ffu);
		ui_round(cx + H(8), cy + H(-4), HS(12), HS(12), HS(6), 0xffff6080u);
		ui_round(cx + H(-6), cy + H(6), HS(12), HS(12), HS(6), 0xff80ff80u);
		break;
	case 5:		/* a speech bubble with three dots */
		ui_round(cx + H(-22), cy + H(-16), HS(44), HS(28), HS(10), w);
		for (int k = 0; k < 8; k++)
			ui_rect(cx + H(-12 + k), cy + H(10), HS(8 - k), HS(2), w), ui_rect(cx + H(-12), cy + H(10 + k), HS(8 - k), HS(1), w);
		for (int k = 0; k < 3; k++)
			ui_round(cx + H(-13 + k * 10), cy + H(-5), HS(6), HS(6), HS(3), tiles[5].colour);
		break;
	case 6:		/* a ring with a nail through it */
		ui_round(cx + H(-18), cy + H(-18), HS(36), HS(36), HS(18), w);
		ui_round(cx + H(-12), cy + H(-12), HS(24), HS(24), HS(12), tiles[6].colour);
		ui_rect(cx + H(-3), cy + H(-22), HS(6), HS(36), w);
		for (int k = 0; k < 6; k++)
			ui_rect(cx + H(-3 + k / 2), cy + H(14 + k), HS(6 - k), HS(1), w);
		break;
	case 7:		/* a mouse pointer */
		for (int k = 0; k < 11; k++)
			ui_rect(cx - 5, cy - 10 + k, k + 1, 1, w);
		ui_rect(cx - 1, cy, 3, 6, w);
		break;
	case 8:		/* a game pad: a cross on the left, two buttons on the right */
		ui_round(cx + H(-24), cy + H(-12), HS(48), HS(24), HS(10), w);
		ui_rect(cx + H(-17), cy + H(-2), HS(14), HS(4), tiles[8].colour);
		ui_rect(cx + H(-12), cy + H(-7), HS(4), HS(14), tiles[8].colour);
		ui_round(cx + H(6), cy + H(0), HS(7), HS(7), HS(3), tiles[8].colour);
		ui_round(cx + H(13), cy + H(-7), HS(7), HS(7), HS(3), tiles[8].colour);
		break;
	case 9:		/* a switch */
		ui_round(cx + H(-22), cy + H(-10), HS(44), HS(20), HS(10), w);
		ui_round(cx + H(2), cy + H(-7), HS(14), HS(14), HS(7), tiles[9].colour);
		break;
#ifdef ANDROID_TILE
	case 10:	/* a robot head: a half dome with two eyes and antennae */
		ui_round(cx + H(-18), cy + H(-12), HS(36), HS(32), HS(16), 0xff3ddc84u);
		ui_rect(cx + H(-18), cy + H(4), HS(36), HS(16), tiles[10].colour);
		ui_round(cx + H(-9), cy + H(-4), HS(6), HS(6), HS(3), tiles[10].colour);
		ui_round(cx + H(4), cy + H(-4), HS(6), HS(6), HS(3), tiles[10].colour);
		ui_rect(cx + H(-14), cy + H(-20), HS(3), HS(8), 0xff3ddc84u);
		ui_rect(cx + H(11), cy + H(-20), HS(3), HS(8), 0xff3ddc84u);
		break;
#endif
#ifdef SAILFISH_TILE
	case 11:	/* a fish: a body, a tail and an eye */
		ui_round(cx + H(-20), cy + H(-10), HS(30), HS(20), HS(10), w);
		for (int k = 0; k < 6; k++)
			ui_rect(cx + H(10 + k * 2), cy + H(-2 - k * 2), HS(4), HS(4 + k * 4), w);
		ui_round(cx + H(-12), cy + H(-4), HS(5), HS(5), HS(2), tiles[11].colour);
		break;
#endif
	}
}

static unsigned long start_s;

static void draw(void)
{
	char line[96], mem[24] = "?", vol[16] = "";
	FILE *f = fopen("/proc/meminfo", "r");
	struct stat st;
	unsigned long up = time(NULL) - start_s;
	long v = 0;

	if (f) {
		char l[80];

		while (fgets(l, sizeof(l), f))
			if (!strncmp(l, "MemAvailable:", 13))
				snprintf(mem, sizeof(mem), "%ld MB", strtol(l + 13, NULL, 10) / 1024);
		fclose(f);
	}
	if (nsnd_ctl(NSND_VOLUME, 0, &v, NULL, NULL) == 0)
		snprintf(vol, sizeof(vol), "  %ld dB", v);
	ui_rect(0, 0, VW, VH, C_BG);
	ui_rect(0, 0, VW, 24, C_BAR);
	ui_text(8, 8, "Linux", 1, C_TEXT, 0);
	int have = stat("/mnt/ipod/iPod_Control", &st) == 0;
	char why[48] = "";

	if (!have) {
		/* the reason, from init (the flash driver's messages) */
		FILE *w = fopen("/tmp/ipod-why", "r");

		if (w) {
			if (fgets(why, sizeof(why), w))
				why[strcspn(why, "\n")] = 0;
			fclose(w);
		}
	}
	snprintf(line, sizeof(line), "%lu:%02lu  %s free%s  %s", up / 60, up % 60, mem, vol,
		 have ? "iPod files" : "no iPod files");
	ui_text(VW - 8 - ui_text_w(line, 1), 8, line, 1, C_DIM, 0);
	for (int i = 0; i < NT; i++) {
		int x, y, w, h;
		uint32_t c = tiles[i].colour;

		tile_box(i, &x, &y, &w, &h);
		if (i == pressed)
			c = (c & 0xff000000u) | ((c >> 1) & 0x7f7f7fu);
		ui_round(x, y, w, h, 8, c);
		icon(i, x + w / 2, y + 10);
		ui_text_c(x + w / 2, y + 22, tiles[i].name, 2, 0xffffffffu);
		ui_text_c(x + w / 2, y + 39, tiles[i].hint, 1, 0xffe0e0e0u);
	}
	if (!have && why[0]) {
		snprintf(line, sizeof(line), "No iPod files: %s", why);
		ui_text_c(VW / 2, VH - 12, line, 1, 0xffffb000u);
	} else {
		ui_text_c(VW / 2, VH - 12, "Hold Power 1 s: back here.  Hold Home 2 s: iPod", 1, C_DIM);
	}
	ui_flush();
}

/* Back from any tile: hold Power for 1 second. The launcher keeps its own
 * copy of the button events while a tile runs (every reader of an input
 * device gets every event), so this works the same way in every tile
 * without changing them: the tile's process group gets SIGTERM, then
 * SIGKILL 1.5 s later if it is still there. Power was chosen because
 * the iPod has shown its Power presses reach programs started from here
 * (term's keyboard on/off); Home presses did not (unexplained so far;
 * buttons.c logs every PMU change for "dmesg | grep buttons"). */
#define BACK_HOLD_MS 1000
#define BACK_KILL_MS 1500

static void run(int i, int tty, int ts, int bt)
{
	unsigned long power_at = 0, term_at = 0;
	int killed = 0;
	pid_t p;
	int status;

	printf("launcher: %s\n", tiles[i].name);
	fflush(stdout);
	ui_drain(bt);
	p = fork();
	if (p == 0) {
		setpgid(0, 0);
		signal(SIGUSR1, SIG_DFL);
		signal(SIGUSR2, SIG_DFL);
		setenv("TERM_HOME_EXITS", "1", 1);
		execvp(tiles[i].argv[0], (char *const *)tiles[i].argv);
		_exit(127);
	}
	if (p > 0) {
		setpgid(p, p);
		for (;;) {
			struct pollfd pf = { bt, POLLIN, 0 };
			struct input_event e;
			pid_t r = waitpid(p, &status, WNOHANG);

			if (r == p || (r < 0 && errno != EINTR))
				break;
			poll(&pf, bt >= 0 ? 1 : 0, 50);
			while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e)) {
				if (e.type != EV_KEY || e.code != KEY_POWER || e.value == 2)
					continue;
				power_at = e.value ? (ui_ms() ? ui_ms() : 1) : 0;
			}
			if (power_at && !term_at && ui_ms() - power_at >= BACK_HOLD_MS) {
				printf("launcher: Power held, closing %s\n", tiles[i].name);
				fflush(stdout);
				kill(-p, SIGTERM);
				kill(p, SIGTERM);
				term_at = ui_ms() ? ui_ms() : 1;
			}
			if (term_at && !killed && ui_ms() - term_at >= BACK_KILL_MS) {
				kill(-p, SIGKILL);
				kill(p, SIGKILL);
				killed = 1;
			}
		}
	}
	/* back: take the screen again */
	own_screen();
	if (tty >= 0)
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	usleep(150000);
	ui_drain(ts);
	ui_drain(bt);
	paused = 0;
	printf("launcher: back from %s\n", tiles[i].name);
	fflush(stdout);
}

int main(void)
{
	struct ui_touch t = { 0 };
	unsigned long last = 0;
	int ts, bt, tty;

	if (ui_open() < 0) {
		fprintf(stderr, "launcher: no 240x432 framebuffer\n");
		return 1;
	}
	ts = ui_input("touch");
	bt = ui_input("buttons");
	if (ts < 0) {
		fprintf(stderr, "launcher: no touch screen\n");
		return 1;
	}
	tty = open("/dev/tty1", O_RDWR | O_CLOEXEC);
	if (tty >= 0)
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	signal(SIGUSR1, on_sig);
	signal(SIGUSR2, on_sig);
	signal(SIGCHLD, SIG_DFL);
	start_s = time(NULL);
	own_screen();
	printf("launcher: ready\n");
	fflush(stdout);
	draw();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		struct input_event e;
		int launch = -1;

		poll(p, bt >= 0 ? 2 : 1, 1000);
		if (resumed) {
			resumed = 0;
			ui_drain(ts);
			ui_drain(bt);
			pressed = -1;
			draw();
			continue;
		}
		while (read(ts, &e, sizeof(e)) == sizeof(e)) {
			if (!ui_touch_event(&t, &e) || paused)
				continue;
			if (t.down && !t.was) {
				pressed = tile_at(t.x, t.y);
				draw();
			} else if (!t.down && t.was) {
				if (pressed >= 0 && tile_at(t.x, t.y) == pressed)
					launch = pressed;
				pressed = -1;
				draw();
			}
			t.was = t.down;
		}
		ui_drain(bt);
		if (paused)
			continue;
		if (launch >= 0) {
			run(launch, tty, ts, bt);
			t.was = t.down = 0;
			draw();
			last = ui_ms();
		} else if (ui_ms() - last >= 1000) {
			draw();		/* the clock and free memory */
			last = ui_ms();
		}
	}
}
