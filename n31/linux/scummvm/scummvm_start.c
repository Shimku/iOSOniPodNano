// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * scummvm: the ScummVM tile. A small program that stays in the RAM disk;
 * ScummVM itself (several MB) is kept packed (xz) and unpacked into RAM
 * only while a game runs.
 *
 *  1. finds the games on the iPod, read-only, in Apps/Data/ScummVM/:
 *       sky/       Beneath a Steel Sky (floppy 1.3: sky.dnr, sky.dsk)
 *       queen/     Flight of the Amazon Queen (floppy: queen.1)
 *       lure/      Lure of the Temptress (Disk1-4.vga, Lure.exe)
 *       drascula/  Drascula: The Vampire Strikes Back (Packet.001)
 *       engine-data/  sky.cpt, queen.tbl, lure.dat, drascula.dat (ScummVM's)
 *     and shows them as tiles (tap one; Play/Pause takes the first);
 *  2. checks the chosen game's files (size and CRC-32 against the versions
 *     scummvm.org distributes) and shows a plain page if one is missing or
 *     damaged;
 *  3. checks free memory (the unpacked program plus what the game needs)
 *     and shows a "Not enough memory" page rather than starting;
 *  4. unpacks ScummVM into /tmp/scummvm and runs the game, with its
 *     settings and saved games in /tmp/scummvm too (RAM: gone after a
 *     restart; nothing is written to the iPod);
 *  5. afterwards removes the unpacked program and gives the screen back.
 * "scummvm GAME" (sky, queen, lure, drascula) starts one game directly.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "font8x8.h"

#define VW 432
#define VH 240

#define DATA_DIR "/mnt/ipod/Apps/Data/ScummVM"
#define RAM_DIR  "/tmp/scummvm"
#define PACKED   "/usr/share/scummvm/scummvm.xz"
#define PROG     RAM_DIR "/scummvm-bin"

#ifndef PROG_KB			/* the unpacked program (set by scummvm.mk) */
#define PROG_KB 4096
#endif
#define BASE_MB 3		/* program data, sound, screen buffers, settings */

struct gfile { const char *name; uint32_t size, crc; };
struct game {
	const char *id, *dir, *title, *licence;
	unsigned mb;		/* the game's own memory, measured in NanoEmu */
	uint32_t colour;
	struct gfile files[6];
	struct gfile edata;	/* engine data file from ScummVM */
};

/* the freeware versions from https://www.scummvm.org/games/ (sizes and
 * CRC-32 of the files in those zips; scummvm.mk checks the zips by
 * SHA-256) */
static const struct game games[] = {
	{ "sky", "sky", "Beneath a Steel Sky", "Revolution, freeware", SKY_MB, 0x2c5d8a,
	  { { "sky.dnr", 11564, 0xd4db73a3 }, { "sky.dsk", 8830435, 0x04c3f1d0 } },
	  { "sky.cpt", 419427, 0xa7957203 } },
	{ "queen", "queen", "Flight of the Amazon Queen", "freeware", QUEEN_MB, 0x1d6a8a,
	  { { "queen.1", 22677657, 0x2038cd82 } },
	  { "queen.tbl", 1100505, 0xd713b1ab } },
	{ "lure", "lure", "Lure of the Temptress", "Revolution, freeware", LURE_MB, 0x8a5a1d,
	  { { "Disk1.vga", 618944, 0x354736ed }, { "Disk2.vga", 659616, 0xee6d4cf8 },
	    { "Disk3.vga", 699072, 0x9b2ed166 }, { "Disk4.vga", 618208, 0xa80dbb8c },
	    { "Lure.exe", 136956, 0xcf3fa6d9 } },
	  { "lure.dat", 768832, 0xd616bea5 } },
	{ "drascula", "drascula", "Drascula", "Alcachofa Soft, freeware", DRASCULA_MB, 0x8a1d3b,
	  { { "Packet.001", 32847563, 0x3e79eec3 } },
	  { "drascula.dat", 259625, 0xb36f7b0e } },
};
#define NGAMES (int)(sizeof(games) / sizeof(games[0]))

static uint32_t *fb;
static int fb_stride, tty = -1, tty_mode = KD_TEXT, term_pid, ts = -1, bt = -1;
static volatile pid_t child;

/* ---------- screen ---------- */
static void px(int x, int y, uint32_t c)
{
	if ((unsigned)x < VW && (unsigned)y < VH)
		fb[x * fb_stride + (239 - y)] = c;
}

static void rect(int x, int y, int w, int h, uint32_t c)
{
	for (int i = x; i < x + w; i++)
		for (int j = y; j < y + h; j++)
			px(i, j, c);
}

static void text(int x, int y, const char *s, int scale, uint32_t c)
{
	for (; *s; s++, x += 8 * scale) {
		const unsigned char *g = font8x8 + (unsigned char)*s * 8;

		for (int r = 0; r < 8; r++)
			for (int k = 0; k < 8; k++)
				if (g[r] & (0x80 >> k))
					rect(x + k * scale, y + r * scale, scale, scale, c);
	}
}

/* a full-screen message: title in colour, lines below (\n separated) */
static void page(uint32_t colour, const char *title, const char *fmt, ...)
{
	char body[900];
	va_list ap;
	int y = 52;

	va_start(ap, fmt);
	vsnprintf(body, sizeof(body), fmt, ap);
	va_end(ap);
	printf("scummvm: %s\n%s\n", title, body);
	rect(0, 0, VW, VH, 0x000000);
	rect(0, 0, VW, 6, colour);
	text(16, 18, title, 2, colour);
	for (char *l = body, *n; l && y < VH - 10; l = n, y += 14) {
		char line[54];
		size_t len;

		n = strchr(l, '\n');
		if (n)
			*n++ = 0;
		len = strlen(l);
		while (len > 53 && y < VH - 24) {	/* too long: wrap at a space */
			size_t cut = 53;

			while (cut > 20 && l[cut] != ' ')
				cut--;
			if (l[cut] != ' ')
				cut = 53;
			snprintf(line, sizeof(line), "%.*s", (int)cut, l);
			text(16, y, line, 1, 0xe0e0e0);
			l += cut + (l[cut] == ' ');
			len = strlen(l);
			y += 14;
		}
		snprintf(line, sizeof(line), "%.53s", l);
		text(16, y, line, 1, 0xe0e0e0);
	}
}

static void term_signal(int sig)
{
	if (term_pid > 0)
		kill(term_pid, sig);
}

static void restore(void)
{
	if (tty >= 0) {
		ioctl(tty, KDSETMODE, tty_mode);
		close(tty);
		tty = -1;
	}
	term_signal(SIGUSR2);	/* term or the launcher draws again */
	term_pid = 0;
}

static void on_signal(int s)
{
	if (child > 0) {	/* ScummVM saves nothing on the iPod: just stop it */
		kill(child, s);
		return;
	}
	unlink(PROG);
	restore();
	_exit(1);
}

static void drain(void)
{
	struct input_event e;

	while (read(ts, &e, sizeof(e)) > 0 || read(bt, &e, sizeof(e)) > 0)
		;
}

/* wait for a button or a touch (or 60 s) */
static void wait_any(void)
{
	struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
	struct input_event e;

	usleep(300000);
	drain();
	for (int t = 0; t < 600; t++)
		if (poll(p, 2, 100) > 0)
			for (int i = 0; i < 2; i++)
				while (p[i].fd >= 0 && read(p[i].fd, &e, sizeof(e)) == sizeof(e))
					if (e.type == EV_KEY && e.value == 1)
						return;
}

static void stop_with(int code)
{
	wait_any();
	unlink(PROG);
	restore();
	exit(code);
}

static double now_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

/* ---------- checks ---------- */
static uint32_t crc_tab[256];
static uint32_t crc32_buf(uint32_t c, const uint8_t *p, size_t n)
{
	if (!crc_tab[1])
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t r = i;

			for (int k = 0; k < 8; k++)
				r = (r >> 1) ^ (0xedb88320u & -(r & 1u));
			crc_tab[i] = r;
		}
	c = ~c;
	while (n--)
		c = crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
	return ~c;
}

/* NULL = good; otherwise why not */
static const char *check_file(const char *path, const struct gfile *g, int bar_y)
{
	static uint8_t buf[256 * 1024];
	int fd = open(path, O_RDONLY);
	struct stat st;
	uint32_t c = 0, done = 0;
	ssize_t r;

	if (fd < 0)
		return "is missing";
	if (fstat(fd, &st) || st.st_size != (off_t)g->size) {
		close(fd);
		return "has the wrong size (damaged, or a different version)";
	}
	rect(16, bar_y, 400, 6, 0x303030);
	while ((r = read(fd, buf, sizeof(buf))) > 0) {
		c = crc32_buf(c, buf, (size_t)r);
		done += (uint32_t)r;
		rect(16, bar_y, (int)((uint64_t)400 * done / g->size), 6, 0x40c040);
	}
	close(fd);
	if (r < 0)
		return "cannot be read";
	if (done != g->size || c != g->crc)
		return "is damaged (its CRC-32 does not match)";
	return NULL;
}

static int has_game(const struct game *g)
{
	char p[160];

	snprintf(p, sizeof(p), DATA_DIR "/%s/%s", g->dir, g->files[0].name);
	return !access(p, R_OK);
}

static unsigned mem_available_kb(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	char k[64];
	unsigned long v = 0, kb = 0;

	if (!f)
		return 0;
	while (fscanf(f, "%63s %lu kB", k, &v) == 2)
		if (!strcmp(k, "MemAvailable:")) {
			kb = v;
			break;
		}
	fclose(f);
	return (unsigned)kb;
}

/* ---------- choosing ---------- */
static void tile_box(int i, int *x, int *y, int *w, int *h)
{
	*w = 196;
	*h = 74;
	*x = 14 + (i % 2) * 208;
	*y = 56 + (i / 2) * 86;
}

static int choose(const int *found, int n)
{
	struct input_event e;
	int x = 0, y = 0, down = 0;

	page(0x2c5d8a, "ScummVM", "Tap a game.  (Read from the iPod, read-only.)");
	for (int i = 0; i < n; i++) {
		const struct game *g = &games[found[i]];
		int tx, ty, tw, th;
		char t1[40], t2[40];
		const char *sp;

		tile_box(i, &tx, &ty, &tw, &th);
		rect(tx, ty, tw, th, g->colour);
		/* the title on up to two lines */
		snprintf(t1, sizeof(t1), "%s", g->title);
		t2[0] = 0;
		if (strlen(t1) > 22 && (sp = strrchr(g->title, ' ')) != NULL) {
			snprintf(t1, sizeof(t1), "%.*s", (int)(sp - g->title), g->title);
			snprintf(t2, sizeof(t2), "%s", sp + 1);
		}
		text(tx + 10, ty + 12, t1, strlen(t1) > 11 ? 1 : 2, 0xffffff);
		if (t2[0])
			text(tx + 10, ty + 26, t2, 1, 0xffffff);
		text(tx + 10, ty + th - 18, g->licence, 1, 0xd0d0d0);
	}
	text(16, 228, "Power: ScummVM menu (save, load, quit) in a game", 1, 0x909090);
	drain();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };

		if (poll(p, 2, 100) <= 0)
			continue;
		while (ts >= 0 && read(ts, &e, sizeof(e)) == sizeof(e)) {
			if (e.type == EV_ABS && e.code == ABS_X) x = e.value;
			if (e.type == EV_ABS && e.code == ABS_Y) y = e.value;
			if (e.type == EV_KEY && e.code == BTN_TOUCH) {
				if (down && !e.value) {
					int vx = y, vy = 239 - x;

					for (int i = 0; i < n; i++) {
						int tx, ty, tw, th;

						tile_box(i, &tx, &ty, &tw, &th);
						if (vx >= tx && vx < tx + tw && vy >= ty && vy < ty + th)
							return found[i];
					}
				}
				down = e.value;
			}
		}
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (e.type == EV_KEY && e.value == 1 && e.code == KEY_PLAYPAUSE)
				return found[0];
	}
}

static int open_by_name(const char *want)
{
	char path[32], name[64];

	for (int i = 0; i < 8; i++) {
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY | O_NONBLOCK);
		if (fd < 0)
			continue;
		name[0] = 0;
		ioctl(fd, EVIOCGNAME(sizeof(name)), name);
		if (strstr(name, want))
			return fd;
		close(fd);
	}
	return -1;
}

int main(int argc, char **argv)
{
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	int fbfd = open("/dev/fb0", O_RDWR), found[NGAMES], n = 0, pick = -1, pfd[2], st = 0;
	const struct game *g;
	const char *why = NULL;
	char path[200], which[200], last[200] = "", gamedir[160];
	unsigned avail, need;
	FILE *pf;
	double t0;

	if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f) ||
	    v.xres != 240 || v.yres != 432 || v.bits_per_pixel != 32) {
		fprintf(stderr, "scummvm: no 240 x 432 screen\n");
		return 1;
	}
	fb = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
	if (fb == MAP_FAILED) {
		perror("scummvm: mmap");
		return 1;
	}
	fb_stride = (int)(f.line_length / 4);
	ts = open_by_name("touch");
	bt = open_by_name("buttons");
	pf = fopen("/tmp/term.pid", "r");
	if (pf) {
		if (fscanf(pf, "%d", &term_pid) != 1)
			term_pid = 0;
		fclose(pf);
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	term_signal(SIGUSR1);	/* term / the launcher stops drawing */
	usleep(100000);
	tty = open("/dev/tty1", O_RDWR);
	if (tty >= 0) {
		int m = KD_TEXT;

		if (!ioctl(tty, KDGETMODE, &m))
			tty_mode = m;
		ioctl(tty, KDSETMODE, KD_GRAPHICS);
	}
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGHUP, on_signal);

	for (int i = 0; i < NGAMES; i++) {
		if (argc > 1 && !strcmp(argv[1], games[i].id))
			pick = i;
		if (has_game(&games[i]))
			found[n++] = i;
	}
	if (argc > 1 && pick < 0) {
		page(0xffb000, "ScummVM", "Unknown game \"%s\".\nKnown: sky, queen, lure, drascula.\n\n"
		     "Press any button.", argv[1]);
		stop_with(1);
	}
	if (!n && pick < 0) {
		page(0xffb000, "No ScummVM games", "ScummVM needs games on the iPod, in\n"
		     "  Apps/Data/ScummVM/sky, queen, lure or drascula\n"
		     "  and Apps/Data/ScummVM/engine-data\n"
		     "(all from the kit's scummvm-extra folder).\n\n"
		     "Copy them there, then start ScummVM again.\n\n%s\n\nPress any button.",
		     access("/mnt/ipod/Apps", F_OK) ? "(The iPod's files are not available in Linux.)" : "");
		stop_with(1);
	}
	if (pick < 0)
		pick = choose(found, n);
	g = &games[pick];
	printf("scummvm: game %s (%s)\n", g->id, g->title);

	/* the game's files, then ScummVM's data file for it */
	page(g->colour, g->title, "Checking the game files ...");
	t0 = now_s();
	for (int i = 0; i < 7 && !why; i++) {
		const struct gfile *gf = i < 6 ? &g->files[i] : &g->edata;

		if (!gf->name)
			continue;
		if (i < 6)
			snprintf(which, sizeof(which), DATA_DIR "/%s/%s", g->dir, gf->name);
		else
			snprintf(which, sizeof(which), DATA_DIR "/engine-data/%s", gf->name);
		text(16, 80 + 12 * i, gf->name, 1, 0xa0a0a0);
		why = check_file(which, gf, 84 + 12 * i);
	}
	printf("scummvm: files checked in %.0f ms: %s\n", (now_s() - t0) * 1000, why ? why : "good");
	if (why) {
		page(0xff4040, "Game file problem", "%s\n%s.\n\nCopy it again from the kit's scummvm-extra\n"
		     "folder (the same folder layout).\nNothing was changed on the iPod.\n\nPress any button.",
		     which + strlen("/mnt/ipod/"), why);
		stop_with(1);
	}

	/* memory: the unpacked program, plus what the game needs */
	avail = mem_available_kb();
	need = PROG_KB + (BASE_MB + g->mb) * 1024;
	printf("scummvm: memory available %u KB, needs %u KB\n", avail, need);
	if (avail < need) {
		page(0xffb000, "Not enough memory", "Free memory:      %u MB\n%s needs: %u MB\n\n"
		     "Turn Bluetooth off in Settings, or restart\nLinux, and try again.\n\n"
		     "Nothing was changed on the iPod.\n\nPress any button.",
		     avail / 1024, g->id, (need + 1023) / 1024);
		stop_with(1);
	}

	/* ScummVM into RAM */
	page(g->colour, g->title, "Starting ScummVM ...");
	mkdir(RAM_DIR, 0755);
	mkdir(RAM_DIR "/saves", 0755);
	t0 = now_s();
	if (system("xz -dc " PACKED " > " PROG ".tmp && chmod 755 " PROG ".tmp && mv " PROG ".tmp " PROG)) {
		unlink(PROG ".tmp");
		page(0xff4040, "ScummVM could not start", "Unpacking ScummVM into memory failed\n"
		     "(probably not enough memory).\n\nNothing was changed on the iPod.\n\nPress any button.");
		stop_with(1);
	}
	printf("scummvm: unpacked in %.0f ms\n", (now_s() - t0) * 1000);

	snprintf(gamedir, sizeof(gamedir), DATA_DIR "/%s", g->dir);
	if (pipe(pfd)) {
		pfd[0] = pfd[1] = -1;
	}
	child = fork();
	if (child == 0) {
		static char *av[16];
		int k = 0;

		if (pfd[1] >= 0) {
			dup2(pfd[1], 2);
			close(pfd[0]);
			close(pfd[1]);
		}
		if (chdir(RAM_DIR)) { }
		setenv("HOME", RAM_DIR, 1);
		av[k++] = "scummvm";
		av[k++] = "--config=" RAM_DIR "/scummvm.ini";
		av[k++] = "--savepath=" RAM_DIR "/saves";
		av[k++] = "--extrapath=" DATA_DIR "/engine-data";
		av[k++] = "--gui-theme=builtin";
		av[k++] = "--subtitles";
		av[k++] = "-p";
		av[k++] = gamedir;
		av[k++] = (char *)g->id;
		av[k] = NULL;
		execv(PROG, av);
		_exit(127);
	}
	if (pfd[1] >= 0)
		close(pfd[1]);
	/* pass ScummVM's messages on, keeping the last line for the page */
	if (pfd[0] >= 0) {
		char buf[512], cur[200];
		ssize_t r;
		size_t ll = 0;

		while ((r = read(pfd[0], buf, sizeof(buf))) != 0) {
			if (r < 0) {
				if (errno == EINTR)
					continue;
				break;
			}
			if (write(2, buf, (size_t)r)) { }
			for (ssize_t i = 0; i < r; i++) {
				if (buf[i] == '\n') {
					cur[ll] = 0;
					if (ll)
						memcpy(last, cur, ll + 1);
					ll = 0;
				} else if (ll < sizeof(cur) - 1) {
					cur[ll++] = buf[i];
				}
			}
		}
		close(pfd[0]);
	}
	while (waitpid(child, &st, 0) < 0 && errno == EINTR)
		;
	child = 0;
	unlink(PROG);
	snprintf(path, sizeof(path), "%s", last);
	if (WIFSIGNALED(st) && WTERMSIG(st) != SIGTERM && WTERMSIG(st) != SIGINT) {
		page(0xff4040, "ScummVM stopped", "ScummVM stopped unexpectedly (signal %d).\n\n%s\n\n"
		     "Saved games stay in memory until Linux restarts.\nNothing was changed on the iPod.\n\n"
		     "Press any button.", WTERMSIG(st), path);
		stop_with(1);
	}
	if (WIFEXITED(st) && WEXITSTATUS(st) != 0) {
		page(0xff4040, "ScummVM stopped", "ScummVM stopped with an error (%d):\n\n%s\n\n"
		     "Saved games stay in memory until Linux restarts.\nNothing was changed on the iPod.\n\n"
		     "Press any button.", WEXITSTATUS(st), path);
		stop_with(1);
	}
	printf("scummvm: finished\n");
	restore();
	return 0;
}
