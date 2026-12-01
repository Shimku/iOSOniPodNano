// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * quake: Quake on the iPod nano 7G under Linux. The engine is
 * quakegeneric (id Software's 1996 WinQuake with its software renderer,
 * GPL-2.0-or-later, fetched at build time at a fixed commit); its sound
 * mixer files come from id's own GPL release (also fetched). This file is
 * the iPod's part: screen, touch and buttons, files, start-up checks.
 *
 * Game data, read-only from the iPod:
 *   Apps/Data/Quake/LibreQuake/pak0.pak, pak1.pak  LibreQuake 0.09-beta
 *       (art and sounds BSD-3-Clause, game code GPL-2.0; from the kit)
 *   Apps/Data/Quake/id1/pak0.pak  optional: id Software's shareware (or
 *       your own) game data, if you copy it there yourself
 * With both, a page asks which one. The pak files are linked from a folder
 * in RAM (/tmp/quake/id1), which is also where the settings (config.cfg)
 * and saved games go: memory only, gone after a restart. Nothing is ever
 * written to the iPod (writes outside /tmp/quake are refused here too).
 *
 * Held sideways, Home on the right; the game draws at the screen's own
 * 432 x 240.
 *   Touch, left 58%: a stick that starts where the finger lands:
 *     up/down = forward/back, left/right = turn (menus: up/down/left/right)
 *   Touch, right: FIRE (lower button; Enter in menus), JUMP (upper
 *     button; back in menus), WPN (next weapon); elsewhere on the right,
 *     dragging looks around (left/right and up/down).
 *   Play/Pause: fire (Enter in menus).  Volume +: jump ("yes" in menus).
 *   Volume -: next weapon.  Power: menu (Esc).  Home: scores; held 2 s,
 *   back to the iPod (the kernel does this).
 *
 * Before the game starts it checks, and shows a plain page instead of
 * crashing: no game data; damaged game data (structure, and for LibreQuake
 * size and CRC-32 against the release); not enough free memory. Quake's
 * own fatal errors are shown on the screen too.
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
#include <time.h>
#include <unistd.h>

#include "quakedef.h"
#include "d_local.h"
#include "quakegeneric.h"
#include "font8x8.h"

#define VW 432
#define VH 240

#define DATA_DIR  "/mnt/ipod/Apps/Data/Quake"
#define RAM_DIR   "/tmp/quake"
#ifndef HEAP_MB
#define HEAP_MB   16    /* Quake's own memory (hunk, zone, cache) */
#endif
#define EXTRA_MB  6     /* program, picture buffers, surface cache, sound */

static uint32_t *fb;
static int fb_stride;   /* in pixels */
static int tty = -1, tty_mode = KD_TEXT, term_pid, ts = -1, bt = -1;
static unsigned frames;
static double start_t;

/* ---------- screen ---------- */
static void px(int x, int y, uint32_t c)
{
	if ((unsigned)x < VW && (unsigned)y < VH)
		fb[x * fb_stride + (239 - y)] = c | 0xff000000u;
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
	char body[700];
	va_list ap;
	int y = 52;

	va_start(ap, fmt);
	vsnprintf(body, sizeof(body), fmt, ap);
	va_end(ap);
	printf("quake: %s\n%s\n", title, body);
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
		if (len > 53) {		/* too long for the screen: wrap at a space */
			size_t cut = 53;

			while (cut > 20 && l[cut] != ' ')
				cut--;
			if (l[cut] != ' ')
				cut = 53;
			snprintf(line, sizeof(line), "%.*s", (int)cut, l);
			text(16, y, line, 1, 0xe0e0e0);
			l += cut + (l[cut] == ' ');
			y += 14;
		}
		snprintf(line, sizeof(line), "%.53s", l);
		text(16, y, line, 1, 0xe0e0e0);
	}
}

static void ring(int cx, int cy, int r, uint32_t c)
{
	for (int a = 0; a < 64; a++) {
		/* 64 points around: integer approximation, cheap enough */
		static const signed char s64[64] = {
			0, 6, 12, 18, 24, 30, 35, 40, 45, 49, 53, 56, 59, 61, 62, 63,
			64, 63, 62, 61, 59, 56, 53, 49, 45, 40, 35, 30, 24, 18, 12, 6,
			0, -6, -12, -18, -24, -30, -35, -40, -45, -49, -53, -56, -59, -61, -62, -63,
			-64, -63, -62, -61, -59, -56, -53, -49, -45, -40, -35, -30, -24, -18, -12, -6 };
		int x = cx + s64[a] * r / 64, y = cy + s64[(a + 16) & 63] * r / 64;

		rect(x - 1, y - 1, 2, 2, c);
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

static volatile sig_atomic_t playing, stop_asked;

static void on_signal(int s)
{
	(void)s;
	if (playing) {		/* the game loop ends at the next frame */
		stop_asked = 1;
		return;
	}
	restore();
	_exit(1);
}

/* wait for a button or a touch (or 60 s) */
static void wait_any(void)
{
	struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
	struct input_event e;

	usleep(300000);
	while (read(ts, &e, sizeof(e)) > 0 || read(bt, &e, sizeof(e)) > 0)
		;
	for (int t = 0; t < 600; t++)
		if (poll(p, 2, 100) > 0)
			for (int i = 0; i < 2; i++)
				while (p[i].fd >= 0 && read(p[i].fd, &e, sizeof(e)) == sizeof(e))
					if (e.type == EV_KEY && e.value == 1)
						return;
}

static void stop_with(void)
{
	wait_any();
	restore();
	exit(1);
}

/* ---------- checks before the game ---------- */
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

static uint32_t le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* LibreQuake 0.09-beta lite (checked at build time by SHA-256 of its zip) */
static const struct { const char *name; uint32_t size, crc; } lq_known[] = {
	{ "pak0.pak", LQ_PAK0_SIZE, LQ_PAK0_CRC },
	{ "pak1.pak", LQ_PAK1_SIZE, LQ_PAK1_CRC },
};

/* 0 = good; otherwise why not. need: bit 0 gfx.wad, 1 progs.dat, 2 start map */
static const char *check_pak(const char *path, unsigned *has, uint32_t want_size, uint32_t want_crc,
			     int bar_y)
{
	static char why[120];
	int fd = open(path, O_RDONLY);
	struct stat st;
	uint8_t h[12], *d;
	uint32_t n, dir, size;

	if (fd < 0 || fstat(fd, &st))
		return "cannot be opened";
	size = (uint32_t)st.st_size;
	if (st.st_size < 12 || st.st_size > 0x7fffffff || pread(fd, h, 12, 0) != 12) {
		close(fd);
		return "is too short to be a pak file";
	}
	if (memcmp(h, "PACK", 4)) {
		close(fd);
		return "does not start like a Quake pak file";
	}
	dir = le32(h + 4);
	n = le32(h + 8);
	if (n % 64 || n == 0 || n > 64 * 8192 || dir > size || n > size - dir) {
		close(fd);
		return "has a damaged directory";
	}
	d = malloc(n);
	if (!d || pread(fd, d, n, dir) != (ssize_t)n) {
		free(d);
		close(fd);
		return "cannot be read";
	}
	for (uint32_t i = 0; i < n; i += 64) {
		uint32_t o = le32(d + i + 56), l = le32(d + i + 60);
		const char *nm = (const char *)d + i;

		if (o > size || l > size - o) {
			snprintf(why, sizeof(why), "has a file past the end (number %u)", (unsigned)(i / 64));
			free(d);
			close(fd);
			return why;
		}
		if (!strncmp(nm, "gfx.wad", 56))
			*has |= 1;
		if (!strncmp(nm, "progs.dat", 56))
			*has |= 2;
		if (!strncmp(nm, "maps/start.bsp", 56))
			*has |= 4;
	}
	free(d);
	if (!want_size) {
		close(fd);
		return 0;
	}
	if (size != want_size) {
		close(fd);
		return "has the wrong size (damaged, or not LibreQuake 0.09-beta)";
	}
	{
		static uint8_t buf[256 * 1024];
		uint32_t c = 0, done = 0;
		ssize_t r;

		rect(16, bar_y, 400, 10, 0x303030);
		while ((r = read(fd, buf, sizeof(buf))) > 0) {
			c = crc32_buf(c, buf, (size_t)r);
			done += (uint32_t)r;
			rect(16, bar_y, (int)((uint64_t)400 * done / size), 10, 0x40c040);
		}
		close(fd);
		if (done != size || c != want_crc)
			return "is damaged (CRC-32 does not match LibreQuake 0.09-beta)";
	}
	return 0;
}

static unsigned mem_available_mb(void)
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
	return (unsigned)(kb / 1024);
}

/* ---------- input ---------- */
#define KQ 64
static int kq[KQ][2];
static unsigned kq_r, kq_w;

static unsigned menu_keys;
static unsigned char held[256];

/* a key for Quake; a release only for a key it saw pressed (a key whose
 * release went missing would be taken as held and ignored afterwards) */
static void key(int down, int k)
{
	if (k < 0 || k > 255 || (!down && !held[k]) || ((kq_w + 1) % KQ) == kq_r)
		return;
	held[k] = (unsigned char)down;
	if (down)
		menu_keys++;
	kq[kq_w][0] = down;
	kq[kq_w][1] = k;
	kq_w = (kq_w + 1) % KQ;
}

static int in_game(void)
{
	return key_dest == key_game;
}

/* Quake's menu state (menu.c: a global enum; same values, same size) */
extern enum { MS_NONE, MS_MAIN, MS_SP, MS_LOAD, MS_SAVE, MS_MP, MS_SETUP, MS_NET, MS_OPTIONS,
	      MS_VIDEO, MS_KEYS, MS_HELP, MS_QUIT, MS_SERIAL, MS_MODEM, MS_LAN, MS_GAMEOPT,
	      MS_SEARCH, MS_SLIST } m_state;
extern qboolean scr_drawdialog;	/* a yes/no question on screen (screen.c) */

/* Volume +/- in the menus: up and down a row (Play picks it). In the
 * "quit?" box and in yes/no questions ("start a new game?") Volume +
 * is yes and Volume - is no: Quit in the main menu, then Volume +, goes
 * back to the home screen. */
static int menu_key(int up)
{
	if (key_dest == key_menu && m_state != MS_QUIT && !scr_drawdialog)
		return up ? K_UPARROW : K_DOWNARROW;
	return up ? 'y' : 'n';
}

static void cmd(const char *c)
{
	Cbuf_AddText((char *)c);
}

/* touch layout (sideways view) */
#define STICK_W 252
#define FIRE_X 384
#define FIRE_Y 184
#define FIRE_R 34
#define JUMP_X 392
#define JUMP_Y 92
#define JUMP_R 26
#define WPN_X 304
#define WPN_Y 210
#define WPN_R 20
#define STICK_R 44

enum { T_NONE, T_STICK, T_FIRE, T_JUMP, T_WPN, T_LOOK };
static int t_x, t_y, t_down, t_abs, t_was, t_mode, t_set, t_ox, t_oy, t_lx, t_ly;
static double t_ms;
static float axes[2];
static int look_dx, look_dy;
static unsigned menu_held;	/* stick as arrows in menus: bits up down left right */
static double menu_rep;

static int inside(int x, int y, int cx, int cy, int r)
{
	return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

/* what was used in the game (one line in the log at the end) */
enum { U_MOVE, U_LOOK, U_FIRE, U_JUMP, U_WPN, U_SCORES, U_MENU, U_N };
static unsigned used[U_N];

static void press(int mode, int down)
{
	if (down && in_game())
		used[mode == T_FIRE ? U_FIRE : mode == T_JUMP ? U_JUMP : mode == T_WPN ? U_WPN :
		     mode == T_STICK ? U_MOVE : U_LOOK]++;
	switch (mode) {
	case T_FIRE:
		if (in_game() || !down)
			cmd(down ? "+attack\n" : "-attack\n");
		if (!in_game() || !down)
			key(down, K_ENTER);
		break;
	case T_JUMP:
		if (in_game() || !down)
			cmd(down ? "+jump\n" : "-jump\n");
		if (!in_game() || !down)
			key(down, K_ESCAPE);
		break;
	case T_WPN:
		if (down && in_game())
			cmd("impulse 10\n");
		break;
	}
}

static void menu_arrows(unsigned want)
{
	static const int k[4] = { K_UPARROW, K_DOWNARROW, K_LEFTARROW, K_RIGHTARROW };
	double now = Sys_FloatTime();

	for (int i = 0; i < 4; i++) {
		unsigned b = 1u << i;

		if ((want & b) && (!(menu_held & b) || now - menu_rep > 0.25)) {
			key(1, k[i]);
			key(0, k[i]);
		}
	}
	if (want != menu_held || now - menu_rep > 0.25)
		menu_rep = now;
	menu_held = want;
}

static void touch_frame(int abs_now)
{
	int vx = t_y, vy = 239 - t_x;	/* panel -> sideways view */

	if (t_down && !t_was) {
		t_set = 0;
		t_ms = Sys_FloatTime();
		abs_now = 0;
	}
	if (t_down && !t_set && (abs_now || Sys_FloatTime() - t_ms >= 0.06)) {
		t_set = 1;
		t_ox = t_lx = vx;
		t_oy = t_ly = vy;
		if (vx < STICK_W)
			t_mode = T_STICK;
		else if (inside(vx, vy, FIRE_X, FIRE_Y, FIRE_R + 8))
			t_mode = T_FIRE;
		else if (inside(vx, vy, JUMP_X, JUMP_Y, JUMP_R + 8))
			t_mode = T_JUMP;
		else if (inside(vx, vy, WPN_X, WPN_Y, WPN_R + 8))
			t_mode = T_WPN;
		else
			t_mode = T_LOOK;
		press(t_mode, 1);
	}
	if (t_down && t_set) {
		if (t_mode == T_STICK) {
			float ax = (float)(vx - t_ox) / STICK_R, ay = (float)(vy - t_oy) / STICK_R;

			axes[0] = ax > 1 ? 1 : ax < -1 ? -1 : ax;
			axes[1] = ay > 1 ? 1 : ay < -1 ? -1 : ay;
			if (!in_game()) {
				unsigned w = 0;

				if (vy - t_oy < -18) w |= 1;
				if (vy - t_oy > 18) w |= 2;
				if (vx - t_ox < -18) w |= 4;
				if (vx - t_ox > 18) w |= 8;
				menu_arrows(w);
			}
		} else if (t_mode == T_LOOK) {
			look_dx += vx - t_lx;
			look_dy += vy - t_ly;
		}
		t_lx = vx;
		t_ly = vy;
	}
	if (!t_down && t_was) {
		press(t_mode, 0);
		axes[0] = axes[1] = 0;
		menu_held = 0;
		t_mode = T_NONE;
		t_set = 0;
	}
	t_was = t_down;
}

static void read_input(void)
{
	struct input_event e;

	while (ts >= 0 && read(ts, &e, sizeof(e)) == sizeof(e)) {
		if (e.type == EV_ABS && e.code == ABS_X) { t_x = e.value; t_abs = 1; }
		if (e.type == EV_ABS && e.code == ABS_Y) { t_y = e.value; t_abs = 1; }
		if (e.type == EV_KEY && e.code == BTN_TOUCH)
			t_down = e.value;
		if (e.type == EV_SYN) {
			touch_frame(t_abs);
			t_abs = 0;
		}
	}
	if (t_down && !t_set)
		touch_frame(0);	/* the 60 ms case */
	if (t_down && t_mode == T_STICK && !in_game())
		touch_frame(0);	/* arrow repeat while held still */
	while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e)) {
		int d;

		if (e.type != EV_KEY || e.value == 2)
			continue;
		d = e.value;
		switch (e.code) {
		case KEY_PLAYPAUSE:
			press(T_FIRE, d);	/* counted as FIRE */
			break;
		case KEY_VOLUMEUP:
			if (d && in_game())
				used[U_JUMP]++;
			if (in_game() || !d)
				cmd(d ? "+jump\n" : "-jump\n");
			if (!in_game() || !d)
				key(d, menu_key(1));
			break;
		case KEY_VOLUMEDOWN:
			if (d && in_game()) {
				used[U_WPN]++;
				cmd("impulse 10\n");
			}
			if (!in_game() || !d)
				key(d, menu_key(0));
			break;
		case KEY_POWER:
			key(d, K_ESCAPE);
			break;
		case KEY_HOME:
			if (d && in_game())
				used[U_SCORES]++;
			if (in_game() || !d)
				cmd(d ? "+showscores\n" : "-showscores\n");
			break;
		}
	}
}

/* quakegeneric's input interface (in_null.c) */
int QG_GetKey(int *down, int *k)
{
	if (kq_r == kq_w)
		return 0;
	*down = kq[kq_r][0];
	*k = kq[kq_r][1];
	kq_r = (kq_r + 1) % KQ;
	return 1;
}

void QG_GetMouseMove(int *x, int *y)
{
	/* left/right through Quake's mouse turn; up/down here, as Quake
	 * would otherwise move forward with it (no mouse look) */
	*x = look_dx * 3;
	*y = 0;
	if (look_dy) {
		cl.viewangles[PITCH] += look_dy * 0.35f;
		if (cl.viewangles[PITCH] > 80) cl.viewangles[PITCH] = 80;
		if (cl.viewangles[PITCH] < -70) cl.viewangles[PITCH] = -70;
		V_StopPitchDrift();
	}
	look_dx = look_dy = 0;
}

void QG_GetJoyAxes(float *a)
{
	in_mlook.state &= ~1;	/* LibreQuake's default.cfg turns mouse look on */
	if (!in_game())
		return;
	a[QUAKEGENERIC_JOY_AXIS_X] = axes[0];	/* turn */
	a[QUAKEGENERIC_JOY_AXIS_Y] = axes[1];	/* forward (up is negative) */
}

/* ---------- video ---------- */
viddef_t vid;
static byte vid_buffer[VW * VH];
static short zbuffer[VW * VH];
static byte *surfcache;
static uint32_t pal[256];

void VID_SetPalette(unsigned char *p)
{
	for (int i = 0; i < 256; i++)
		pal[i] = 0xff000000u | (uint32_t)p[3 * i] << 16 | p[3 * i + 1] << 8 | p[3 * i + 2];
}

void VID_ShiftPalette(unsigned char *p)
{
	VID_SetPalette(p);
}

void VID_Init(unsigned char *palette)
{
	int size;

	vid.width = vid.conwidth = VW;
	vid.height = vid.conheight = VH;
	vid.maxwarpwidth = WARP_WIDTH;
	vid.maxwarpheight = WARP_HEIGHT;
	vid.aspect = 1.0;
	vid.numpages = 1;
	vid.colormap = host_colormap;
	vid.fullbright = 256 - LittleLong(*((int *)vid.colormap + 2048));
	vid.buffer = vid.conbuffer = vid_buffer;
	vid.rowbytes = vid.conrowbytes = VW;
	d_pzbuffer = zbuffer;
	size = D_SurfaceCacheForRes(VW, VH);
	surfcache = malloc(size);
	if (!surfcache)
		Sys_Error("no memory for the surface cache (%d bytes)", size);
	D_InitCaches(surfcache, size);
	VID_SetPalette(palette);
}

void VID_Shutdown(void)
{
}

static void overlay(void)
{
	uint32_t dim = 0x808080, hi = 0xffffff;

	if (!in_game())
		return;
	ring(FIRE_X, FIRE_Y, FIRE_R, t_mode == T_FIRE ? hi : dim);
	text(FIRE_X - 16, FIRE_Y - 4, "FIRE", 1, t_mode == T_FIRE ? hi : dim);
	ring(JUMP_X, JUMP_Y, JUMP_R, t_mode == T_JUMP ? hi : dim);
	text(JUMP_X - 16, JUMP_Y - 4, "JUMP", 1, t_mode == T_JUMP ? hi : dim);
	ring(WPN_X, WPN_Y, WPN_R, t_mode == T_WPN ? hi : dim);
	text(WPN_X - 12, WPN_Y - 4, "WPN", 1, t_mode == T_WPN ? hi : dim);
	if (t_mode == T_STICK) {
		ring(t_ox, t_oy, STICK_R, hi);
		ring(t_lx, t_ly, 12, hi);
	} else {
		ring(70, 172, STICK_R, dim);
	}
}

void VID_Update(vrect_t *rects)
{
	(void)rects;
	frames++;
	for (int x = 0; x < VW; x++) {
		uint32_t *col = fb + x * fb_stride + 239;
		const byte *src = vid_buffer + x;

		for (int y = 0; y < VH; y++, src += VW)
			col[-y] = pal[*src];
	}
	overlay();
}

void D_BeginDirectRect(int x, int y, byte *pbitmap, int width, int height)
{
	(void)x; (void)y; (void)pbitmap; (void)width; (void)height;
}

void D_EndDirectRect(int x, int y, int width, int height)
{
	(void)x; (void)y; (void)width; (void)height;
}

/* ---------- system ---------- */
qboolean isDedicated;

#define MAX_HANDLES 16
static FILE *sys_handles[MAX_HANDLES];

static int findhandle(void)
{
	for (int i = 1; i < MAX_HANDLES; i++)
		if (!sys_handles[i])
			return i;
	Sys_Error("out of file handles");
	return -1;
}

int Sys_FileOpenRead(char *path, int *hndl)
{
	int i = findhandle();
	FILE *f = fopen(path, "rb");
	long len;

	if (!f) {
		*hndl = -1;
		return -1;
	}
	sys_handles[i] = f;
	*hndl = i;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	return (int)len;
}

/* only inside RAM_DIR (memory); anything else goes nowhere */
static int ram_path(const char *path)
{
	return !strncmp(path, RAM_DIR "/", sizeof(RAM_DIR)) && !strstr(path, "..");
}

int Sys_FileOpenWrite(char *path)
{
	int i = findhandle();
	FILE *f;

	if (!ram_path(path)) {
		printf("quake: refused to write %s (the iPod is read-only)\n", path);
		f = fopen("/dev/null", "wb");
	} else {
		f = fopen(path, "wb");
	}
	if (!f)
		Sys_Error("Error opening %s: %s", path, strerror(errno));
	sys_handles[i] = f;
	return i;
}

void Sys_FileClose(int h)
{
	fclose(sys_handles[h]);
	sys_handles[h] = NULL;
}

void Sys_FileSeek(int h, int position)
{
	fseek(sys_handles[h], position, SEEK_SET);
}

int Sys_FileRead(int h, void *dest, int count)
{
	return (int)fread(dest, 1, count, sys_handles[h]);
}

int Sys_FileWrite(int h, void *data, int count)
{
	return (int)fwrite(data, 1, count, sys_handles[h]);
}

int Sys_FileTime(char *path)
{
	return access(path, R_OK) ? -1 : 1;
}

void Sys_mkdir(char *path)
{
	if (ram_path(path))
		mkdir(path, 0755);
}

void Sys_MakeCodeWriteable(unsigned long startaddr, unsigned long length)
{
	(void)startaddr; (void)length;
}

void Sys_DebugLog(char *file, char *fmt, ...)
{
	(void)file; (void)fmt;
}

void Sys_Error(char *error, ...)
{
	char msg[300];
	va_list ap;

	va_start(ap, error);
	vsnprintf(msg, sizeof(msg), error, ap);
	va_end(ap);
	printf("quake: Sys_Error: %s\n", msg);
	page(0xff4040, "Quake stopped", "%.52s\n%.52s\n%.52s\n\nNothing was changed on the iPod.\n\n"
	     "Press any button.", msg, strlen(msg) > 52 ? msg + 52 : "",
	     strlen(msg) > 104 ? msg + 104 : "");
	stop_with();
}

void Sys_Printf(char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static void report(void)
{
	double t = Sys_FloatTime() - start_t;

	printf("quake: %u frames in %.1f s (%.1f frames/s)\n", frames, t, t > 0 ? frames / t : 0);
	printf("quake: used in the game: move %u, look %u, fire %u, jump %u, weapon %u, scores %u;"
	       " menu keys %u\n", used[U_MOVE], used[U_LOOK], used[U_FIRE], used[U_JUMP], used[U_WPN],
	       used[U_SCORES], menu_keys);
}

void Sys_Quit(void)
{
	static int once;

	if (!once++)
		Host_Shutdown();	/* settings to /tmp/quake, sound off */
	report();
	restore();
	exit(0);
}

double Sys_FloatTime(void)
{
	struct timespec t;
	static time_t base;

	clock_gettime(CLOCK_MONOTONIC, &t);
	if (!base)
		base = t.tv_sec;
	return (double)(t.tv_sec - base) + t.tv_nsec * 1e-9;
}

char *Sys_ConsoleInput(void)
{
	return NULL;
}

void Sys_Sleep(void)
{
	usleep(1000);
}

void Sys_SendKeyEvents(void)
{
	read_input();
}

void Sys_HighFPPrecision(void)
{
}

void Sys_LowFPPrecision(void)
{
}

/* ---------- start ---------- */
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

static int exists(const char *p)
{
	return !access(p, R_OK);
}

/* both kinds of game data on the iPod: tap one (or Play: LibreQuake) */
static int choose(void)
{
	struct input_event e;
	int x = 0, y = 0, down = 0;

	page(0x40c040, "Quake", "Which game data?\n\n\n\n\n\n\n\n(Both are read from the iPod, read-only.)");
	rect(16, 80, 190, 80, 0x2d6a4f);
	text(28, 106, "LibreQuake", 2, 0xffffff);
	text(28, 132, "free, BSD/GPL", 1, 0xe0e0e0);
	rect(226, 80, 190, 80, 0x8a3b12);
	text(238, 106, "id1 data", 2, 0xffffff);
	text(238, 132, "your own pak0.pak", 1, 0xe0e0e0);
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

					if (vy >= 70 && vy < 170 && vx < VW / 2)
						return 0;
					if (vy >= 70 && vy < 170 && vx >= VW / 2)
						return 1;
				}
				down = e.value;
			}
		}
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (e.type == EV_KEY && e.value == 1 && e.code == KEY_PLAYPAUSE)
				return 0;
	}
}

/* started by initramfs/xzrun from a copy unpacked into RAM: delete it now
 * (the running program keeps its pages; they are freed when it ends) */
static void drop_unpacked_copy(void)
{
	const char *p = getenv("NANO7_UNPACKED");
	char d[96];

	if (!p || strncmp(p, "/tmp/.run-", 10) || strlen(p) >= sizeof(d))
		return;
	unlink(p);
	snprintf(d, sizeof(d), "%s", p);
	if (strrchr(d, '/'))
		*strrchr(d, '/') = 0;
	rmdir(d);
	unsetenv("NANO7_UNPACKED");
}

int main(int argc, char **argv)
{
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	static quakeparms_t parms;
	static char *qargv[48];
	int fbfd = open("/dev/fb0", O_RDWR), qargc = 0, use_id = -1;
	unsigned avail, need, has = 0;
	const char *why = NULL;
	char which[80];
	FILE *pf;
	double old;

	drop_unpacked_copy();
	if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f) ||
	    v.xres != 240 || v.yres != 432 || v.bits_per_pixel != 32) {
		fprintf(stderr, "quake: no 240 x 432 screen\n");
		return 1;
	}
	fb = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
	if (fb == MAP_FAILED) {
		perror("quake: mmap");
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

	/* which game data: "-data lq" / "-data id" from the shell, else ask */
	for (int i = 1; i + 1 < argc; i++)
		if (!strcmp(argv[i], "-data"))
			use_id = !strcmp(argv[i + 1], "id");
	{
		int lq = exists(DATA_DIR "/LibreQuake/pak0.pak"), id = exists(DATA_DIR "/id1/pak0.pak");

		if (!lq && !id) {
			page(0xffb000, "No Quake game data", "Quake needs game data on the iPod:\n\n"
			     "  Apps/Data/Quake/LibreQuake/pak0.pak\n  and pak1.pak (from the kit), or your own\n"
			     "  Apps/Data/Quake/id1/pak0.pak\n\nCopy them there, then start Quake again.\n\n%s\n\n"
			     "Press any button.",
			     access("/mnt/ipod/Apps", F_OK) ? "(The iPod's files are not available in Linux.)" : "");
			stop_with();
		}
		if (use_id < 0)
			use_id = lq && id ? choose() : id && !lq;
		if (use_id && !id)
			use_id = 0;
		if (!use_id && !lq)
			use_id = 1;
	}

	page(0x40c040, "Quake", "Checking the game data ...");
	{
		double t0 = Sys_FloatTime();

		if (use_id) {
			snprintf(which, sizeof(which), "%s", DATA_DIR "/id1/pak0.pak");
			why = check_pak(which, &has, 0, 0, 200);
			if (!why && exists(DATA_DIR "/id1/pak1.pak")) {
				snprintf(which, sizeof(which), "%s", DATA_DIR "/id1/pak1.pak");
				why = check_pak(which, &has, 0, 0, 200);
			}
		} else {
			for (unsigned k = 0; k < 2 && !why; k++) {
				snprintf(which, sizeof(which), DATA_DIR "/LibreQuake/%s", lq_known[k].name);
				why = check_pak(which, &has, lq_known[k].size, lq_known[k].crc, 200 + 14 * k);
			}
		}
		if (!why && (has & 7) != 7)
			why = "lacks a file the game needs (gfx.wad, progs.dat or maps/start.bsp)";
		printf("quake: %s data checked in %.0f ms: %s\n", use_id ? "id1" : "LibreQuake",
		       (Sys_FloatTime() - t0) * 1000, why ? why : "good");
	}
	if (why) {
		page(0xff4040, "Quake data damaged", "%s\n%s.\n\n%s\nNothing was changed on the iPod.\n\n"
		     "Press any button.", which, why,
		     use_id ? "This is your own file; copy it again." : "Copy it from the kit again.");
		stop_with();
	}

	/* memory: Quake's own memory plus the rest */
	avail = mem_available_mb();
	need = HEAP_MB + EXTRA_MB;
	printf("quake: memory available %u MB, needs %u MB\n", avail, need);
	if (avail < need) {
		page(0xffb000, "Not enough memory", "Free memory: %u MB\nQuake needs:  %u MB\n\n"
		     "Turn Bluetooth off in Settings, or restart\nLinux, and try again.\n\n"
		     "Nothing was changed on the iPod.\n\nPress any button.", avail, need);
		stop_with();
	}

	/* the game folder in RAM: links to the pak files, and where the
	 * settings and saved games go */
	mkdir(RAM_DIR, 0755);
	mkdir(RAM_DIR "/id1", 0755);
	unlink(RAM_DIR "/id1/pak0.pak");
	unlink(RAM_DIR "/id1/pak1.pak");
	if (use_id) {
		if (symlink(DATA_DIR "/id1/pak0.pak", RAM_DIR "/id1/pak0.pak")) { }
		if (exists(DATA_DIR "/id1/pak1.pak") &&
		    symlink(DATA_DIR "/id1/pak1.pak", RAM_DIR "/id1/pak1.pak")) { }
	} else {
		if (symlink(DATA_DIR "/LibreQuake/pak0.pak", RAM_DIR "/id1/pak0.pak")) { }
		if (symlink(DATA_DIR "/LibreQuake/pak1.pak", RAM_DIR "/id1/pak1.pak")) { }
	}
	if (chdir(RAM_DIR)) { }
	setenv("HOME", RAM_DIR, 1);

	parms.memsize = HEAP_MB * 1024 * 1024;
	parms.membase = malloc(parms.memsize);
	if (!parms.membase) {
		page(0xffb000, "Not enough memory", "Quake could not get its %u MB.\n\nPress any button.",
		     (unsigned)HEAP_MB);
		stop_with();
	}
	parms.basedir = RAM_DIR;
	parms.cachedir = NULL;
	qargv[qargc++] = argv[0];
	for (int i = 1; i < argc && qargc < 40; i++) {
		if (!strcmp(argv[i], "-data") && i + 1 < argc) {
			i++;
			continue;
		}
		qargv[qargc++] = argv[i];
	}
	/* the iPod's controls: the stick is a joystick; always run */
	qargv[qargc++] = "+joystick";
	qargv[qargc++] = "1";
	qargv[qargc++] = "+cl_forwardspeed";
	qargv[qargc++] = "400";
	qargv[qargc++] = "+cl_backspeed";
	qargv[qargc++] = "400";
	qargv[qargc] = NULL;
	COM_InitArgv(qargc, qargv);
	parms.argc = com_argc;
	parms.argv = com_argv;
	printf("quake: starting (%s data, %u MB for the game)\n", use_id ? "id1" : "LibreQuake",
	       (unsigned)HEAP_MB);
	Host_Init(&parms);
	start_t = old = Sys_FloatTime();
	frames = 0;
	playing = 1;
	while (!stop_asked) {
		double now = Sys_FloatTime();

		Host_Frame(now - old);
		old = now;
	}
	Host_Shutdown();
	report();
	restore();
	return 1;
}
