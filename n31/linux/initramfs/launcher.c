// SPDX-License-Identifier: GPL-2.0
/*
 * launcher: the home screen of Linux on the iPod nano. Held sideways
 * (Home on the right), eight tiles: Shell, Story, Doom, Music, Paint, Chat,
 * Quake, Settings.
 * A tap opens one; each comes back here when it ends:
 *   Shell  term, the on-screen shell (Home goes back)
 *   Story  term running story (Play or Home goes back)
 *   Doom   doom (quit from its menu)
 *   Music  music (Home goes back)
 *   Paint  paint (Power goes back)
 *   Chat   term running llm (Home goes back)
 *   Quake  quake (quit from its menu)
 *   Settings  settings: the USB serial console switch (Home goes back)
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
	{ "Story", "Tiny LLM", 0xff5a4fcfu,
	  { "term", "sh", "-c", "story; printf '\\nPlay or Home: back\\n'; read x", NULL } },
	{ "Doom", "Freedoom", 0xffb02e26u, { "doom", NULL } },
	{ "Music", "iPod songs", 0xffd9480fu, { "music", NULL } },
	{ "Paint", "draw", 0xff1f6feb, { "paint", NULL } },
	{ "Chat", "bigger LLM", 0xff0f7b6cu, { "term", "llm", NULL } },
	{ "Quake", "LibreQuake", 0xff7a4a1eu, { "quake", NULL } },
	{ "Settings", "USB, Bluetooth", 0xff57606au, { "settings", NULL } },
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

/* tiles: two rows of four; the bottom row's widths follow the names
 * (Settings is the longest at 16 px a letter) */
static void tile_box(int i, int *x, int *y, int *w, int *h)
{
	static const short bx[4] = { 8, 100, 192, 292 }, bw[4] = { 84, 84, 92, 132 };

	*h = 88;
	*y = 32 + (i / 4) * (88 + 8);
	if (i < 4) {
		*w = 98;
		*x = 8 + i * (98 + 8);
	} else {
		*w = bw[i - 4];
		*x = bx[i - 4];
	}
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

/* simple pictures, drawn with rectangles */
static void icon(int i, int cx, int cy)
{
	uint32_t w = 0xffffffffu;

	switch (i) {
	case 0:		/* > _ */
		for (int k = 0; k < 8; k++) {
			ui_rect(cx - 22 + k * 2, cy - 12 + k * 2, 4, 4, w);
			ui_rect(cx - 22 + k * 2, cy + 12 - k * 2, 4, 4, w);
		}
		ui_rect(cx + 2, cy + 10, 20, 4, w);
		break;
	case 1:		/* a page with lines */
		ui_rect(cx - 16, cy - 18, 32, 36, w);
		for (int k = 0; k < 4; k++)
			ui_rect(cx - 11, cy - 11 + k * 7, k == 3 ? 12 : 22, 3, tiles[1].colour);
		break;
	case 2:		/* crosshair */
		ui_round(cx - 16, cy - 16, 32, 32, 16, w);
		ui_round(cx - 12, cy - 12, 24, 24, 12, tiles[2].colour);
		ui_rect(cx - 20, cy - 2, 40, 4, w);
		ui_rect(cx - 2, cy - 20, 4, 40, w);
		break;
	case 3:		/* two notes */
		ui_round(cx - 18, cy + 6, 14, 10, 5, w);
		ui_round(cx + 6, cy + 2, 14, 10, 5, w);
		ui_rect(cx - 7, cy - 16, 3, 26, w);
		ui_rect(cx + 17, cy - 20, 3, 26, w);
		ui_rect(cx - 7, cy - 20, 27, 5, w);
		break;
	case 4:		/* dots of colour */
		ui_round(cx - 18, cy - 8, 12, 12, 6, 0xffffd040u);
		ui_round(cx - 4, cy - 16, 12, 12, 6, 0xff40d0ffu);
		ui_round(cx + 8, cy - 4, 12, 12, 6, 0xffff6080u);
		ui_round(cx - 6, cy + 6, 12, 12, 6, 0xff80ff80u);
		break;
	case 5:		/* a speech bubble with three dots */
		ui_round(cx - 22, cy - 16, 44, 28, 10, w);
		for (int k = 0; k < 8; k++)
			ui_rect(cx - 12 + k, cy + 10, 8 - k, 2, w), ui_rect(cx - 12, cy + 10 + k, 8 - k, 1, w);
		for (int k = 0; k < 3; k++)
			ui_round(cx - 13 + k * 10, cy - 5, 6, 6, 3, tiles[5].colour);
		break;
	case 6:		/* a ring with a nail through it */
		ui_round(cx - 18, cy - 18, 36, 36, 18, w);
		ui_round(cx - 12, cy - 12, 24, 24, 12, tiles[6].colour);
		ui_rect(cx - 3, cy - 22, 6, 36, w);
		for (int k = 0; k < 6; k++)
			ui_rect(cx - 3 + k / 2, cy + 14 + k, 6 - k, 1, w);
		break;
	case 7:		/* a switch */
		ui_round(cx - 22, cy - 10, 44, 20, 10, w);
		ui_round(cx + 2, cy - 7, 14, 14, 7, tiles[7].colour);
		break;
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
	snprintf(line, sizeof(line), "%lu:%02lu  %s free%s  %s", up / 60, up % 60, mem, vol,
		 stat("/mnt/ipod/iPod_Control", &st) == 0 ? "iPod files" : "no iPod files");
	ui_text(VW - 8 - ui_text_w(line, 1), 8, line, 1, C_DIM, 0);
	for (int i = 0; i < NT; i++) {
		int x, y, w, h;
		uint32_t c = tiles[i].colour;

		tile_box(i, &x, &y, &w, &h);
		if (i == pressed)
			c = (c & 0xff000000u) | ((c >> 1) & 0x7f7f7fu);
		ui_round(x, y, w, h, 10, c);
		icon(i, x + w / 2, y + 30);
		ui_text_c(x + w / 2, y + 56, tiles[i].name, 2, 0xffffffffu);
		ui_text_c(x + w / 2, y + 76, tiles[i].hint, 1, 0xffe0e0e0u);
	}
	ui_text_c(VW / 2, VH - 12, "Hold Home 2 s: back to the iPod", 1, C_DIM);
	ui_flush();
}

static void run(int i, int tty, int ts, int bt)
{
	pid_t p;
	int status;

	printf("launcher: %s\n", tiles[i].name);
	fflush(stdout);
	p = fork();
	if (p == 0) {
		signal(SIGUSR1, SIG_DFL);
		signal(SIGUSR2, SIG_DFL);
		setenv("TERM_HOME_EXITS", "1", 1);
		execvp(tiles[i].argv[0], (char *const *)tiles[i].argv);
		_exit(127);
	}
	if (p > 0)
		while (waitpid(p, &status, 0) < 0 && errno == EINTR)
			;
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
