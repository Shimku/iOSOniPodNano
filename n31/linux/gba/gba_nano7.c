// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * gba: Game Boy Advance games on the iPod nano 7G under Linux. The
 * emulator is gpSP (libretro's gpsp, GPL-2.0, fetched at build time at a
 * fixed commit) with its ARM dynamic recompiler and its own open-source
 * BIOS (no Nintendo BIOS is used or looked for). This file is the iPod's
 * part, a small libretro front end: screen, touch and buttons, sound,
 * memory, the checks before a game and the Power menu.
 *
 * Games are read only from the iPod: .gba files in Apps/Data/GBA/ (the kit brings
 * two freely licensed ones; your own may go there too). Saved games
 * (battery saves and save states) go to /tmp/gba in RAM: gone when Linux
 * ends. Nothing is ever written to the iPod.
 *
 * Held sideways, Home on the right. The 240 x 160 picture is drawn 1.5
 * times as big (360 x 240) in the middle of the 432 x 240 screen.
 *   Touch, left half of the picture: the D-pad (it starts where the finger
 *     lands; slide to press a direction, eight ways)
 *   Touch, right half of the picture: B (upper half), A (lower half)
 *   Touch, the strips left and right of the picture: L and R
 *   Volume +: A   Volume -: B   Play/Pause: Start
 *   Power: the menu (Resume, Select, Save state, Load state, Quit)
 *   Home held 2 s: back to the iPod (the kernel does this)
 * The touch panel takes one finger, so hold a direction by touch and press
 * A or B with the volume buttons.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <pthread.h>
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

#include "libretro.h"
#include "font8x8.h"
#include "nanosnd.h"

#define VW 432
#define VH 240
#define PX0 36			/* the picture: x 36..395, y 0..239 */
#define PW 360

#define DATA_DIR "/mnt/ipod/Apps/Data/GBA"
#define RAM_DIR "/tmp/gba"
#ifndef BASE_MB
#define BASE_MB 9		/* program, recompiler caches, the GBA's own memory, sound */
#endif
#define SPARE_MB 3		/* left free for the rest of Linux */
#define MAX_GAMES 8

/* the bundled games (size and CRC-32; from gba.mk) */
#ifndef KNOWN_GAMES
#define KNOWN_GAMES
#endif
static const struct { const char *name; uint32_t size, crc; } known[] = { KNOWN_GAMES { NULL, 0, 0 } };

extern unsigned gpsp_rom_buffer_mb;	/* gpsp-nano7.patch */
extern int dynarec_enable;		/* gpSP's: the recompiler is on */
extern uint8_t *rom_translation_cache;
unsigned long nano7_cache_syncs;	/* gba_cache.c */

static uint32_t *fb;
static int fb_stride;
static int tty = -1, tty_mode = KD_TEXT, term_pid, ts = -1, bt = -1;
static volatile sig_atomic_t stop_asked;
static int quit_by_menu;
static int t_x, t_y;	/* the last touch position the panel sent */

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

static void page(uint32_t colour, const char *title, const char *fmt, ...)
{
	char body[700];
	va_list ap;
	int y = 52;

	va_start(ap, fmt);
	vsnprintf(body, sizeof(body), fmt, ap);
	va_end(ap);
	printf("gba: %s\n%s\n", title, body);
	rect(0, 0, VW, VH, 0x000000);
	rect(0, 0, VW, 6, colour);
	text(16, 18, title, 2, colour);
	for (char *l = body, *n; l && y < VH - 10; l = n, y += 14) {
		n = strchr(l, '\n');
		if (n)
			*n++ = 0;
		text(16, y, l, 1, 0xe0e0e0);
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
	term_signal(SIGUSR2);	/* the launcher draws again */
	term_pid = 0;
}

static volatile sig_atomic_t playing;

static void on_signal(int s)
{
	(void)s;
	if (playing) {
		stop_asked = 1;
		return;
	}
	restore();
	_exit(1);
}

static void drain(void)
{
	struct input_event e;

	while ((ts >= 0 && read(ts, &e, sizeof(e)) > 0) || (bt >= 0 && read(bt, &e, sizeof(e)) > 0))
		;
}

static void wait_any_s(int secs)
{
	struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
	struct input_event e;

	usleep(300000);
	drain();
	for (int t = 0; t < secs * 10 && !stop_asked; t++)
		if (poll(p, 2, 100) > 0)
			for (int i = 0; i < 2; i++)
				while (p[i].fd >= 0 && read(p[i].fd, &e, sizeof(e)) == sizeof(e))
					if (e.type == EV_KEY && e.value == 1)
						return;
}

static void stop_with(void)
{
	wait_any_s(60);
	restore();
	exit(1);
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
			uint32_t v = i;

			for (int k = 0; k < 8; k++)
				v = v & 1 ? 0xedb88320u ^ (v >> 1) : v >> 1;
			crc_tab[i] = v;
		}
	c = ~c;
	while (n--)
		c = crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
	return ~c;
}

static unsigned mem_available_mb(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	char k[64];
	unsigned long v;
	unsigned r = 0;

	if (!f)
		return 0;
	while (fscanf(f, "%63s %lu kB", k, &v) == 2)
		if (!strcmp(k, "MemAvailable:")) {
			r = (unsigned)(v / 1024);
			break;
		}
	fclose(f);
	return r;
}

static unsigned long vm_kb(const char *key)
{
	FILE *f = fopen("/proc/self/status", "r");
	char l[128];
	unsigned long v = 0;

	if (!f)
		return 0;
	while (fgets(l, sizeof(l), f))
		if (!strncmp(l, key, strlen(key)))
			v = strtoul(l + strlen(key), NULL, 10);
	fclose(f);
	return v;
}

/* a GBA game? its header's fixed byte and complement check; for the
 * bundled games also the size and CRC-32 of the whole file */
static const char *check_game(const char *path, uint32_t *size_out, int *is_known)
{
	static uint8_t buf[65536];
	FILE *f = fopen(path, "rb");
	struct stat st;
	uint32_t crc = 0, n = 0;
	const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
	int chk = 0, want = -1;
	size_t r;

	*is_known = 0;
	if (!f)
		return "could not be opened";
	if (fstat(fileno(f), &st) || st.st_size < 0xc0) {
		fclose(f);
		return "is too small to be a GBA game";
	}
	if (st.st_size > 32 * 1024 * 1024) {
		fclose(f);
		return "is bigger than 32 MB, too big for a GBA game";
	}
	*size_out = (uint32_t)st.st_size;
	for (int i = 0; known[i].name; i++)
		if (!strcasecmp(known[i].name, base))
			want = i;
	while ((r = fread(buf, 1, sizeof(buf), f)) > 0) {
		if (!n) {
			for (int i = 0xa0; i < 0xbd; i++)
				chk -= buf[i];
			chk = (chk - 0x19) & 0xff;
			if (buf[0xb2] != 0x96 || buf[0xbd] != chk) {
				fclose(f);
				return "does not look like a GBA game (its header check fails)";
			}
		}
		if (want < 0) {
			n += (uint32_t)r;
			break;		/* not one of ours: the header is enough */
		}
		crc = crc32_buf(crc, buf, r);
		n += (uint32_t)r;
	}
	fclose(f);
	if (want >= 0) {
		*is_known = 1;
		if (n != known[want].size || crc != known[want].crc)
			return "is damaged (its size or CRC-32 differs from the kit's)";
	}
	return NULL;
}

/* ---------- the games on the iPod ---------- */
static char games[MAX_GAMES][128];
static int n_games;

static int by_name(const void *a, const void *b)
{
	return strcasecmp(a, b);
}

static void find_games(void)
{
	DIR *d = opendir(DATA_DIR);
	struct dirent *e;

	n_games = 0;
	if (!d)
		return;
	while ((e = readdir(d)) && n_games < MAX_GAMES) {
		size_t l = strlen(e->d_name);

		if (l > 4 && l < sizeof(games[0]) && !strcasecmp(e->d_name + l - 4, ".gba") && e->d_name[0] != '.')
			snprintf(games[n_games++], sizeof(games[0]), "%s", e->d_name);
	}
	closedir(d);
	qsort(games, (size_t)n_games, sizeof(games[0]), by_name);
}

#define ROW0 86		/* the chooser's first row */
static int choose(void)
{
	struct input_event e;
	int down = 0;

	page(0x7b5cd6, "Game Boy Advance", "Tap a game (Play: the first one).\nHome held 2 s: back to the iPod.");
	for (int i = 0; i < n_games; i++) {
		char name[48];

		snprintf(name, sizeof(name), "%.40s", games[i]);
		rect(16, ROW0 + i * 20, 400, 18, i & 1 ? 0x2a2a40 : 0x34345a);
		text(24, ROW0 + 5 + i * 20, name, 1, 0xffffff);
	}
	drain();
	for (;;) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };

		if (stop_asked) {
			restore();
			exit(1);
		}
		if (poll(p, 2, 100) <= 0)
			continue;
		while (ts >= 0 && read(ts, &e, sizeof(e)) == sizeof(e)) {
			if (e.type == EV_ABS && e.code == ABS_X) t_x = e.value;
			if (e.type == EV_ABS && e.code == ABS_Y) t_y = e.value;
			if (e.type == EV_KEY && e.code == BTN_TOUCH) {
				if (down && !e.value) {
					int vy = 239 - t_x, i = (vy - ROW0) / 20;

					if (vy >= ROW0 && i < n_games)
						return i;
				}
				down = e.value;
			}
		}
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (e.type == EV_KEY && e.value == 1 && e.code == KEY_PLAYPAUSE)
				return 0;
	}
}

/* ---------- libretro: video ---------- */
static const uint16_t *frame;
static size_t frame_pitch;
static unsigned long frames, drawn;
static uint32_t lut565[65536];

static void on_video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (data && w == 240 && h == 160) {
		frame = data;
		frame_pitch = pitch / 2;
	}
	frames++;
}

/* 240 x 160 to 360 x 240 (1.5 x, nearest), into the sideways screen.
 * Every two source pixels make three on the screen (a a b) both ways, so
 * each source pixel is looked up once and written to one or two columns
 * (never read back from the screen) */
static void blit(void)
{
	if (!frame)
		return;
	for (int sx = 0; sx < 240; sx++) {
		int x = (3 * sx + (sx & 1)) / 2;	/* 0 (and 1), 2, 3 (and 4), 5, ... */
		uint32_t *d = fb + (PX0 + x) * fb_stride + 239;
		const uint16_t *src = frame + sx;

		if (!(sx & 1)) {
			uint32_t *d2 = d + fb_stride;

			for (int y = 0; y < 160; y += 2, src += 2 * frame_pitch, d -= 3, d2 -= 3) {
				uint32_t a = lut565[src[0]], b = lut565[src[frame_pitch]];

				d[0] = a, d[-1] = a, d[-2] = b;
				d2[0] = a, d2[-1] = a, d2[-2] = b;
			}
		} else {
			for (int y = 0; y < 160; y += 2, src += 2 * frame_pitch, d -= 3) {
				uint32_t a = lut565[src[0]], b = lut565[src[frame_pitch]];

				d[0] = a, d[-1] = a, d[-2] = b;
			}
		}
	}
	drawn++;
}

static void margins(void)
{
	rect(0, 0, PX0, VH, 0x101018);
	rect(PX0 + PW, 0, VW - PX0 - PW, VH, 0x101018);
	text(14, 8, "L", 1, 0x8080a0);
	text(PX0 + PW + 14, 8, "R", 1, 0x8080a0);
	text(PX0 + PW + 14, 60, "B", 1, 0x606078);
	text(PX0 + PW + 14, 176, "A", 1, 0x606078);
	rect(PX0 + PW + 4, 119, 28, 2, 0x303040);
}

/* ---------- libretro: sound ---------- */
#define RATE_IN 32768
#define RING (1 << 15)		/* frames, 1 s at 32768 Hz */
static int16_t ring_buf[RING * 2];
static volatile unsigned ring_w, ring_r;	/* frames, free running */
static volatile int snd_running;
static pthread_t snd_thread;
static struct nsnd snd;
static unsigned long snd_short;	/* times the ring ran dry (not in the menu or the first second) */
static volatile int in_menu;

static size_t on_audio(const int16_t *d, size_t n)
{
	unsigned w = ring_w;

	for (size_t i = 0; i < n; i++) {
		if (w - ring_r >= RING)
			break;
		ring_buf[(w & (RING - 1)) * 2] = d[2 * i];
		ring_buf[(w & (RING - 1)) * 2 + 1] = d[2 * i + 1];
		w++;
	}
	__sync_synchronize();
	ring_w = w;
	return n;
}

static void on_sample(int16_t l, int16_t r)
{
	int16_t d[2] = { l, r };

	on_audio(d, 1);
}

/* 32768 Hz to 44100 Hz, linear, in periods of 512 output frames */
static void *player(void *arg)
{
	static int16_t out[512 * 2];
	uint32_t pos = 0;	/* 16.16 fraction between ring_r and ring_r + 1 */
	const uint32_t step = (uint32_t)((uint64_t)RATE_IN * 65536 / 44100);

	(void)arg;
	while (snd_running) {
		for (int i = 0; i < 512; i++) {
			unsigned r = ring_r;

			if (ring_w - r < 2) {
				out[2 * i] = out[2 * i + 1] = 0;
				if (i == 0 && !in_menu)
					snd_short++;
				continue;
			}
			{
				const int16_t *a = &ring_buf[(r & (RING - 1)) * 2];
				const int16_t *b = &ring_buf[((r + 1) & (RING - 1)) * 2];
				int f = (int)(pos >> 4);	/* 12 bits */

				out[2 * i] = (int16_t)(a[0] + (((b[0] - a[0]) * f) >> 12));
				out[2 * i + 1] = (int16_t)(a[1] + (((b[1] - a[1]) * f) >> 12));
			}
			pos += step;
			ring_r = r + (pos >> 16);
			pos &= 0xffff;
		}
		if (nsnd_write(&snd, out, 512) < 0) {
			/* Bluetooth headphones went away: back to the wired card */
			nsnd_close(&snd, 0);
			if (nsnd_open(&snd, 44100, 1024, 4) < 0)
				break;
		}
	}
	return NULL;
}

/* ---------- libretro: input ---------- */
enum { B_B, B_Y, B_SELECT, B_START, B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_X, B_L, B_R, B_N = 16 };
static unsigned pad_touch, pad_keys, pad_menu;	/* bits by libretro joypad id */
static unsigned menu_frames;	/* how long Select from the menu has been held */
static double menu_s, cpu0;	/* time in the menu; processor time at the start */
static unsigned long used[B_N];
static int t_down, t_was, t_mode, t_ox, t_oy;
enum { T_NONE, T_DPAD, T_A, T_B, T_L, T_R };

static void count(unsigned before, unsigned after)
{
	for (int i = 0; i < B_N; i++)
		if ((after & ~before) & (1u << i))
			used[i]++;
}

static void touch_frame(void)
{
	int vx = t_y, vy = 239 - t_x;	/* panel -> sideways view */
	unsigned before = pad_touch;

	if (t_down && !t_was) {
		t_ox = vx;
		t_oy = vy;
		if (vx < PX0)
			t_mode = T_L;
		else if (vx >= PX0 + PW)
			t_mode = T_R;
		else if (vx < PX0 + PW / 2)
			t_mode = T_DPAD;
		else
			t_mode = vy < VH / 2 ? T_B : T_A;
	}
	pad_touch = 0;
	if (t_down) {
		switch (t_mode) {
		case T_L: pad_touch = 1u << B_L; break;
		case T_R: pad_touch = 1u << B_R; break;
		case T_A: pad_touch = 1u << B_A; break;
		case T_B: pad_touch = 1u << B_B; break;
		case T_DPAD: {
			int dx = vx - t_ox, dy = vy - t_oy;

			if (dx < -10) pad_touch |= 1u << B_LEFT;
			if (dx > 10) pad_touch |= 1u << B_RIGHT;
			if (dy < -10) pad_touch |= 1u << B_UP;
			if (dy > 10) pad_touch |= 1u << B_DOWN;
			/* a long slide moves the centre along: no need to go back */
			if (dx > 40) t_ox = vx - 40;
			if (dx < -40) t_ox = vx + 40;
			if (dy > 40) t_oy = vy - 40;
			if (dy < -40) t_oy = vy + 40;
			break;
		}
		}
	} else {
		t_mode = T_NONE;
	}
	count(before, pad_touch);
	t_was = t_down;
}

static int menu(void);

static void read_input(void)
{
	struct input_event e;

	while (ts >= 0 && read(ts, &e, sizeof(e)) == sizeof(e)) {
		if (e.type == EV_ABS && e.code == ABS_X) t_x = e.value;
		if (e.type == EV_ABS && e.code == ABS_Y) t_y = e.value;
		if (e.type == EV_KEY && e.code == BTN_TOUCH) t_down = e.value;
		if (e.type == EV_SYN)
			touch_frame();
	}
	while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e)) {
		unsigned bit = 0, before = pad_keys;

		if (e.type != EV_KEY || e.value == 2)
			continue;
		switch (e.code) {
		case KEY_VOLUMEUP: bit = 1u << B_A; break;
		case KEY_VOLUMEDOWN: bit = 1u << B_B; break;
		case KEY_PLAYPAUSE: bit = 1u << B_START; break;
		case KEY_POWER:
			if (e.value == 1 && menu())
				stop_asked = quit_by_menu = 1;
			continue;
		default: continue;
		}
		if (e.value)
			pad_keys |= bit;
		else
			pad_keys &= ~bit;
		count(before, pad_keys);
	}
}

static int16_t on_input(unsigned port, unsigned device, unsigned index, unsigned id)
{
	unsigned all = pad_touch | pad_keys | pad_menu;

	(void)index;
	if (port || device != RETRO_DEVICE_JOYPAD)
		return 0;
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
		return (int16_t)all;
	return id < 16 && (all & (1u << id)) ? 1 : 0;
}

static void on_poll(void)
{
}

/* ---------- libretro: environment ---------- */
static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
	va_list ap;

	if (level < RETRO_LOG_WARN)
		return;
	printf("gba: core: ");
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

static bool on_env(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = RAM_DIR;
		return true;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = log_cb;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		static const char *const opts[][2] = {
			{ "gpsp_bios", "builtin" },	/* the open-source BIOS only */
			{ "gpsp_boot_mode", "game" },
			{ "gpsp_drc", "enabled" },
			{ "gpsp_sound_rate", "32768" },
			{ "gpsp_frameskip", "disabled" },
			{ "gpsp_color_correction", "disabled" },
			{ "gpsp_frame_mixing", "disabled" },
			{ "gpsp_rtc_time_source", "system" },
		};

		v->value = NULL;
		for (size_t i = 0; i < sizeof(opts) / sizeof(opts[0]); i++)
			if (!strcmp(v->key, opts[i][0])) {
				v->value = opts[i][1];
				return true;
			}
		return false;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
		return true;
	default:
		return false;
	}
}

/* ---------- saves (RAM only) ---------- */
static char game_name[128], sav_path[192], state_path[192];

static void load_sav(void)
{
	void *p = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	FILE *f;

	if (!p || !n || !(f = fopen(sav_path, "rb")))
		return;
	if (fread(p, 1, n, f) > 0)
		printf("gba: battery save loaded from %s\n", sav_path);
	fclose(f);
}

static void write_sav(void)
{
	void *p = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	FILE *f;

	if (!p || !n || !(f = fopen(sav_path, "wb")))
		return;
	if (fwrite(p, 1, n, f) == n)
		printf("gba: battery save written to %s (%zu bytes)\n", sav_path, n);
	fclose(f);
}

static int save_state(void)
{
	size_t n = retro_serialize_size();
	void *p = n ? malloc(n) : NULL;
	FILE *f;
	int ok = 0;

	if (p && retro_serialize(p, n) && (f = fopen(state_path, "wb"))) {
		ok = fwrite(p, 1, n, f) == n;
		fclose(f);
	}
	free(p);
	printf("gba: save state %s (%zu bytes, %s)\n", ok ? "written" : "FAILED", n, state_path);
	return ok;
}

static int load_state(void)
{
	size_t n = retro_serialize_size();
	void *p = n ? malloc(n) : NULL;
	FILE *f = fopen(state_path, "rb");
	int ok = 0;

	if (p && f && fread(p, 1, n, f) == n)
		ok = retro_unserialize(p, n);
	if (f)
		fclose(f);
	free(p);
	printf("gba: save state %s\n", ok ? "loaded" : "not loaded (none yet)");
	return ok;
}

/* ---------- the Power menu ---------- */
static const char *const items[] = { "Resume", "Select", "Save state", "Load state", "Quit" };
#define N_ITEMS 5

static void draw_menu(const char *note)
{
	rect(PX0 + 60, 20, 240, 200, 0x000000);
	rect(PX0 + 60, 20, 240, 4, 0x7b5cd6);
	text(PX0 + 76, 30, "Menu", 2, 0x7b5cd6);
	for (int i = 0; i < N_ITEMS; i++) {
		rect(PX0 + 76, 56 + i * 30, 208, 26, i & 1 ? 0x2a2a40 : 0x34345a);
		text(PX0 + 88, 65 + i * 30, items[i], 1, 0xffffff);
	}
	if (note)
		text(PX0 + 76, 208, note, 1, 0xa0e0a0);
}

/* 1: quit */
static int menu(void)
{
	struct input_event e;
	int down = 0, res = -1;
	const char *note = NULL;
	double t0 = now_s();

	printf("gba: menu\n");
	in_menu = 1;
	pad_touch = pad_keys = 0;
	t_down = t_was = 0;
	draw_menu(NULL);
	usleep(200000);
	drain();
	while (res < 0 && !stop_asked) {
		struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
		int pick = -1;

		if (poll(p, 2, 100) <= 0)
			continue;
		while (ts >= 0 && read(ts, &e, sizeof(e)) == sizeof(e)) {
			/* the panel sends a position only when it changed: keep
			 * the last one (t_x, t_y) */
			if (e.type == EV_ABS && e.code == ABS_X) t_x = e.value;
			if (e.type == EV_ABS && e.code == ABS_Y) t_y = e.value;
			if (e.type == EV_KEY && e.code == BTN_TOUCH) {
				if (down && !e.value) {
					int vx = t_y, vy = 239 - t_x;

					if (vx >= PX0 + 76 && vx < PX0 + 284 && vy >= 56 && vy < 56 + N_ITEMS * 30)
						pick = (vy - 56) / 30;
				}
				down = e.value;
			}
		}
		while (bt >= 0 && read(bt, &e, sizeof(e)) == sizeof(e))
			if (e.type == EV_KEY && e.value == 1 && (e.code == KEY_PLAYPAUSE || e.code == KEY_POWER))
				pick = 0;
		switch (pick) {
		case 0: res = 0; break;
		case 1:		/* Select: held for 6 frames after the menu */
			pad_menu = 1u << B_SELECT;
			used[B_SELECT]++;
			res = 0;
			break;
		case 2: note = save_state() ? "Saved (in RAM, until Linux ends)" : "Could not save"; draw_menu(note); break;
		case 3: note = load_state() ? "Loaded" : "No saved state yet"; draw_menu(note); break;
		case 4: res = 1; break;
		}
	}
	printf("gba: menu closed (%s) after %.1f s\n", res == 1 ? "quit" : "resume", now_s() - t0);
	menu_s += now_s() - t0;
	in_menu = 0;
	margins();
	drain();
	return res == 1;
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
	struct retro_system_av_info av;
	struct retro_game_info gi;
	char path[256];
	const char *why;
	uint32_t size = 0;
	int fbfd = open("/dev/fb0", O_RDWR), pick = 0, is_known, have_snd, max_frames = -1;
	unsigned avail, rom_mb, buf_mb;
	double t0, t_load, next, fps;
	FILE *pf;

	drop_unpacked_copy();
	if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f) ||
	    v.xres != 240 || v.yres != 432 || v.bits_per_pixel != 32) {
		fprintf(stderr, "gba: no 240 x 432 screen\n");
		return 1;
	}
	fb = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
	if (fb == MAP_FAILED) {
		perror("gba: mmap");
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
	term_signal(SIGUSR1);	/* the launcher stops drawing */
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

	/* gba [GAME.gba] [-frames N] (the tests) */
	path[0] = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-frames") && i + 1 < argc)
			max_frames = atoi(argv[++i]);
		else if (strchr(argv[i], '/'))
			snprintf(path, sizeof(path), "%s", argv[i]);
		else
			snprintf(path, sizeof(path), DATA_DIR "/%s", argv[i]);
	}
	if (!path[0]) {
		find_games();
		if (!n_games) {
			page(0xffb000, "No GBA games", "Games go on the iPod, as .gba files in\n\n  Apps/Data/GBA/\n\n"
			     "The kit brings two freely licensed ones.\nCopy them there, then start again.\n\n%s\n\n"
			     "Press any button.",
			     access("/mnt/ipod/Apps", F_OK) ? "(The iPod's files are not available in Linux.)" : "");
			stop_with();
		}
		if (n_games > 1)
			pick = choose();
		snprintf(path, sizeof(path), DATA_DIR "/%s", games[pick]);
	}
	{
		const char *b = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;

		snprintf(game_name, sizeof(game_name), "%s", b);
		if (strlen(game_name) > 4)
			game_name[strlen(game_name) - 4] = 0;
	}

	page(0x7b5cd6, "Game Boy Advance", "Checking %s ...", game_name);
	t0 = now_s();
	why = check_game(path, &size, &is_known);
	printf("gba: %s checked in %.0f ms (%u bytes%s): %s\n", path, (now_s() - t0) * 1000, size,
	       is_known ? ", from the kit" : "", why ? why : "good");
	if (why) {
		page(0xff4040, "Game file problem", "%s\n%s.\n\n%s\nNothing was changed on the iPod.\n\nPress any button.",
		     path, why, is_known ? "Copy it from the kit again." : "Check the file, or copy it again.");
		stop_with();
	}

	/* memory: the program and the GBA's own, plus the game in 1 MB
	 * blocks; a game bigger than what is free is paged from the flash */
	avail = mem_available_mb();
	rom_mb = (size + (1u << 20) - 1) >> 20;
	printf("gba: memory available %u MB, needs %u MB + the game (%u MB) + %u MB spare\n", avail,
	       (unsigned)BASE_MB, rom_mb, (unsigned)SPARE_MB);
	if (avail < BASE_MB + SPARE_MB + 1) {
		page(0xffb000, "Not enough memory", "Free memory:  %u MB\nThe emulator needs at least %u MB.\n\n"
		     "Turn Bluetooth off in Settings, or restart\nLinux, and try again.\n\n"
		     "Nothing was changed on the iPod.\n\nPress any button.", avail,
		     (unsigned)(BASE_MB + SPARE_MB + 1));
		stop_with();
	}
	buf_mb = avail - BASE_MB - SPARE_MB;
	if (buf_mb > rom_mb)
		buf_mb = rom_mb;
	gpsp_rom_buffer_mb = buf_mb;
	printf("gba: game in memory: %u of %u MB%s\n", buf_mb, rom_mb,
	       buf_mb < rom_mb ? " (the rest is read from the iPod as needed)" : "");

	mkdir(RAM_DIR, 0755);
	snprintf(sav_path, sizeof(sav_path), RAM_DIR "/%s.sav", game_name);
	snprintf(state_path, sizeof(state_path), RAM_DIR "/%s.state", game_name);
	for (int i = 0; i < 65536; i++) {
		unsigned r = (i >> 11) & 31, g = (i >> 5) & 63, b = i & 31;

		lut565[i] = 0xff000000u | (r << 19 | (r >> 2) << 16) | (g << 10 | (g >> 4) << 8) | (b << 3 | b >> 2);
	}

	retro_set_environment(on_env);
	retro_set_video_refresh(on_video);
	retro_set_audio_sample(on_sample);
	retro_set_audio_sample_batch(on_audio);
	retro_set_input_poll(on_poll);
	retro_set_input_state(on_input);
	retro_init();
	memset(&gi, 0, sizeof(gi));
	gi.path = path;
	t0 = now_s();
	if (!retro_load_game(&gi)) {
		page(0xff4040, "The game did not start", "%s\n\ngpSP could not load it.\nNothing was changed on the iPod.\n\n"
		     "Press any button.", path);
		retro_deinit();
		stop_with();
	}
	t_load = now_s() - t0;
	retro_get_system_av_info(&av);
	load_sav();
	printf("gba: %s started in %.2f s (%.2f frames/s, sound %.0f Hz, open-source BIOS, %s)\n", game_name, t_load,
	       av.timing.fps, av.timing.sample_rate,
	       dynarec_enable ? "ARM recompiler" : rom_translation_cache ? "interpreter" : "interpreter: no code cache");

	have_snd = nsnd_open(&snd, 44100, 1024, 4) == 0;
	if (have_snd) {
		snd_running = 1;
		if (pthread_create(&snd_thread, NULL, player, NULL)) {
			snd_running = 0;
			nsnd_close(&snd, 0);
			have_snd = 0;
		}
	}
	printf("gba: sound %s\n", have_snd ? (snd.bt ? "on (Bluetooth)" : "on (wired)") : "off (no sound card)");

	rect(0, 0, VW, VH, 0);
	margins();
	drain();
	fps = av.timing.fps > 1 ? av.timing.fps : 59.7275;
	{
		struct timespec c;

		clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c);
		cpu0 = c.tv_sec + c.tv_nsec * 1e-9;
	}
	t0 = next = now_s();
	playing = 1;
	while (!stop_asked && (max_frames < 0 || (long)frames < max_frames)) {
		unsigned long before = frames;
		double now;

		read_input();
		if (stop_asked)
			break;
		retro_run();
		if (frames == 60 && before == 59)
			snd_short = 0;	/* the start does not count */
		if (pad_menu && frames > before && ++menu_frames >= 6) {
			pad_menu = 0;	/* Select was held for 6 frames (0.1 s) */
			menu_frames = 0;
		}
		next += 1.0 / fps;
		now = now_s();
		/* draw only when not behind: with sound on, the sound keeps the
		 * pace (the ring is kept about 4 frames full) and we are behind
		 * when less than 2 frames of it are left; without, the clock */
		if (have_snd ? ring_w - ring_r > (unsigned)(RATE_IN / fps * 2) : now < next + 0.5 / fps)
			blit();
		if (have_snd) {
			while (!stop_asked && ring_w - ring_r > (unsigned)(RATE_IN / fps * 4))
				usleep(2000);
			if (now > next + 0.25)
				next = now;	/* far behind: no catching up */
		} else {
			if (now < next)
				usleep((useconds_t)((next - now) * 1e6));
			else if (now > next + 0.25)
				next = now;
		}
	}
	playing = 0;
	double t = now_s() - t0 - menu_s, cpu;
	{
		struct timespec c;
		static const char *const nm[B_N] = { "B", "", "Select", "Start", "up", "down", "left", "right",
						     "A", "", "L", "R" };

		clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c);
		cpu = c.tv_sec + c.tv_nsec * 1e-9 - cpu0;
		printf("gba: %lu frames in %.1f s (%.1f frames/s), %lu drawn, processor time %.1f s (%.0f%%)\n", frames,
		       t, t > 0 ? frames / t : 0, drawn, cpu, t > 0 ? 100 * cpu / t : 0);
		printf("gba: buttons used:");
		for (int i = 0; i < 12; i++)
			if (nm[i][0])
				printf(" %s %lu", nm[i], used[i]);
		printf("\n");
	}
	if (have_snd) {
		snd_running = 0;
		pthread_join(snd_thread, NULL);
		printf("gba: sound off (%lu frames played, %lu underruns, ring ran dry %lu times)\n", snd.written,
		       snd.xruns, snd_short);
		nsnd_close(&snd, 0);
	}
	write_sav();
	printf("gba: peak memory %lu KB (VmHWM), recompiler cache syncs %lu\n", vm_kb("VmHWM:"), nano7_cache_syncs);
	if (quit_by_menu) {
		/* the figures on the screen too, for a photo on the iPod */
		page(0x7b5cd6, "Game Boy Advance", "%s: %lu frames in %.0f s\n%.1f frames a second (59.7 is full speed)\n"
		     "%lu pictures drawn\nprocessor busy %.0f%%\nsound ran dry %lu times\n"
		     "peak memory %lu KB\n\nHome screen in 10 s, or press any button.",
		     game_name, frames, t, t > 0 ? frames / t : 0, drawn, t > 0 ? 100 * cpu / t : 0, snd_short,
		     vm_kb("VmHWM:"));
		stop_asked = 0;
		wait_any_s(10);
	}
	retro_unload_game();
	retro_deinit();
	restore();
	return 0;
}
