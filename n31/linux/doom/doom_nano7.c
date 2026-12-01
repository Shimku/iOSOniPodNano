// SPDX-License-Identifier: GPL-2.0
/*
 * doom: Doom on the iPod nano 7G under Linux, using doomgeneric (GPL-2.0,
 * fetched at build time at a fixed commit) and a Freedoom WAD (BSD) that
 * sits on the iPod: Apps/Data/Doom/freedoom1.wad (or freedoom2.wad), read
 * through the read-only flash driver at /mnt/ipod. No id Software WAD is
 * used or looked for.
 *
 * Held sideways, Home on the right (like term and Tiny LLM). The game's
 * 320 x 200 picture is scaled to 384 x 240 in the middle of the 432 x 240
 * view.
 *   Touch, left two thirds: a stick that starts where the finger lands:
 *     up/down = forward/back, left/right = turn; pushed far = run.
 *     In the menus, up/down moves.
 *   Touch, right third: fire (and "select" in the menus).
 *   Play/Pause: fire, and select in the menus.
 *   Volume +: use (open doors, switches), and "yes" in questions.
 *   Volume -: next weapon.
 *   Power: menu (Esc).
 *   Home: map; held 2 s, back to the iPod (the kernel does this).
 *
 * Before the game starts it checks, and shows a plain screen instead of
 * crashing: no WAD found; a damaged WAD (its structure, then its CRC-32
 * against the Freedoom 0.13.0 files); not enough free memory. Doom's own
 * fatal errors are shown on the screen too. Then any button or touch (or
 * 60 s) goes back to the shell.
 *
 * Saved games and settings go to /tmp/doom (memory only: the iPod's
 * storage is never written); they are gone after a restart.
 */
#define _GNU_SOURCE
#include <dirent.h>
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

/* Linux's input codes and doomkeys.h share names: keep Linux's here and use
 * Doom's values by number */
#define DK_RIGHT  0xae
#define DK_LEFT   0xac
#define DK_UP     0xad
#define DK_DOWN   0xaf
#define DK_USE    0xa2
#define DK_FIRE   0xa3
#define DK_ESCAPE 27
#define DK_ENTER  13
#define DK_TAB    9
#define DK_RSHIFT (0x80 + 0x36)

#include "doomgeneric.h"
#include "font8x8.h"

#define VW 432
#define VH 240
#define GX 24           /* game picture: 384 x 240 at x 24 */
#define GW 384

#define WAD_DIR   "/mnt/ipod/Apps/Data/Doom"
#define ZONE_MB   16    /* Doom's own memory (its -mb) */
#define EXTRA_MB  6     /* program, picture, file reads */

static uint32_t *fb;
static int fb_stride;   /* in pixels */
static int tty = -1, tty_mode = KD_TEXT, term_pid, ts = -1, bt = -1;
static uint16_t sx_tab[GW], sy_tab[VH];
static char err_path[] = "/tmp/doom/error.txt";
static unsigned frames;
static uint32_t start_ms;
uint32_t DG_GetTicksMs(void);

/* ---------- screen ---------- */
static void px(int x, int y, uint32_t c)
{
    if ((unsigned)x < VW && (unsigned)y < VH) fb[x * fb_stride + (239 - y)] = c | 0xff000000u;  /* opaque: see ui.h */
}

static void rect(int x, int y, int w, int h, uint32_t c)
{
    for (int i = x; i < x + w; i++)
        for (int j = y; j < y + h; j++) px(i, j, c);
}

static void text(int x, int y, const char *s, int scale, uint32_t c)
{
    for (; *s; s++, x += 8 * scale) {
        const unsigned char *g = font8x8 + (unsigned char)*s * 8;
        for (int r = 0; r < 8; r++)
            for (int k = 0; k < 8; k++)
                if (g[r] & (0x80 >> k)) rect(x + k * scale, y + r * scale, scale, scale, c);
    }
}

/* a full-screen message: title in colour, lines below (\n separated) */
static void screen(uint32_t colour, const char *title, const char *fmt, ...)
{
    char body[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof body, fmt, ap);
    va_end(ap);
    rect(0, 0, VW, VH, 0x000000);
    rect(0, 0, VW, 6, colour);
    text(16, 18, title, 2, colour);
    int y = 52;
    for (char *l = body, *n; l && y < VH - 10; l = n, y += 14) {
        n = strchr(l, '\n');
        if (n) *n++ = 0;
        char line[54];
        snprintf(line, sizeof line, "%.53s", l);
        text(16, y, line, 1, 0xe0e0e0);
    }
    fprintf(stderr, "doom: %s\n%s\n", title, body);
}

static void term_signal(int sig)
{
    if (term_pid > 0) kill(term_pid, sig);
}

static void restore(void)
{
    if (tty >= 0) { ioctl(tty, KDSETMODE, tty_mode); close(tty); tty = -1; }  /* as it was */
    term_signal(SIGUSR2);   /* term draws again */
    term_pid = 0;
}

void doom_sound_stats(void);   /* doom_sound.c */

static void on_signal(int s)
{
    (void)s;
    doom_sound_stats();
    restore();
    _exit(1);
}

/* wait for a button or a touch (or 60 s) */
static void wait_any(void)
{
    struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
    struct input_event e;
    usleep(300000);
    while (read(ts, &e, sizeof e) > 0 || read(bt, &e, sizeof e) > 0) { }  /* drop old */
    for (int t = 0; t < 600; t++) {
        if (poll(p, 2, 100) > 0)
            for (int i = 0; i < 2; i++)
                while (p[i].fd >= 0 && read(p[i].fd, &e, sizeof e) == sizeof e)
                    if (e.type == EV_KEY && e.value == 1) return;
    }
}

static void stop_with(void)
{
    wait_any();
    restore();
    exit(1);
}

/* Doom's fatal errors (I_Error): show its message */
static void on_doom_exit(void)
{
    uint32_t ms = DG_GetTicksMs() - start_ms;
    printf("doom: %u frames in %u.%u s (%u.%u frames/s)\n", frames, ms / 1000, ms / 100 % 10,
           ms ? frames * 1000 / ms : 0, ms ? frames * 10000 / ms % 10 : 0);
    FILE *f = fopen(err_path, "r");
    char line[200] = "", last[200] = "";
    if (f) {
        while (fgets(line, sizeof line, f))
            if (line[0] > ' ') snprintf(last, sizeof last, "%s", line);
        fclose(f);
    }
    if (strstr(last, "Error") || strstr(last, "error") || strstr(last, "failed")) {
        char *nl = strchr(last, '\n');
        if (nl) *nl = 0;
        screen(0xff4040, "Doom stopped", "%.52s\n%.52s\n\nPress any button.", last,
               strlen(last) > 52 ? last + 52 : "");
        wait_any();
    }
    restore();
}

/* ---------- checks before the game ---------- */
static uint32_t crc_tab[256];
static uint32_t crc32_buf(uint32_t c, const uint8_t *p, size_t n)
{
    if (!crc_tab[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t r = i;
            for (int k = 0; k < 8; k++) r = (r >> 1) ^ (0xedb88320u & -(r & 1u));
            crc_tab[i] = r;
        }
    c = ~c;
    while (n--) c = crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}

/* the files of freedoom-0.13.0.zip (checked at build time by sha256) */
static const struct { const char *name; uint32_t size, crc; } known[] = {
    { "freedoom1.wad", FREEDOOM1_SIZE, FREEDOOM1_CRC },
    { "freedoom2.wad", FREEDOOM2_SIZE, FREEDOOM2_CRC },
};

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* 0 = good; otherwise why it is not */
static const char *check_wad(const char *path, int own_file)
{
    static char why[120];
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return "cannot be opened";
    uint32_t size = (uint32_t)st.st_size;
    uint8_t h[12];
    if (st.st_size < 12 || st.st_size > 0x7fffffff || pread(fd, h, 12, 0) != 12) {
        close(fd);
        return "is too short to be a WAD";
    }
    if (memcmp(h, "IWAD", 4)) { close(fd); return "does not start like a game WAD (IWAD)"; }
    uint32_t n = le32(h + 4), dir = le32(h + 8);
    if (n == 0 || n > 65536 || dir > size || (uint64_t)n * 16 > size - dir) {
        close(fd);
        return "has a damaged lump directory";
    }
    uint8_t *d = malloc(n * 16u);
    if (!d || pread(fd, d, n * 16u, dir) != (ssize_t)(n * 16u)) { free(d); close(fd); return "cannot be read"; }
    int need = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t o = le32(d + i * 16), l = le32(d + i * 16 + 4);
        if (o > size || l > size - o) {
            snprintf(why, sizeof why, "has a lump past the end (number %u)", (unsigned)i);
            free(d); close(fd);
            return why;
        }
        const char *nm = (const char *)d + i * 16 + 8;
        if (!strncmp(nm, "PLAYPAL", 8) || !strncmp(nm, "COLORMAP", 8) ||
            !strncmp(nm, "PNAMES", 8) || !strncmp(nm, "TEXTURE1", 8))
            need |= 1 << (nm[0] == 'P' ? (nm[1] == 'L' ? 0 : 2) : (nm[0] == 'C' ? 1 : 3));
        if (!strncmp(nm, "E1M1", 8) || !strncmp(nm, "MAP01", 8)) need |= 16;
    }
    free(d);
    if (need != 31) { close(fd); return "is missing a lump the game needs"; }
    if (own_file) { close(fd); return 0; }  /* -iwad FILE: the structure only */
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    for (unsigned k = 0; k < sizeof known / sizeof known[0]; k++) {
        if (strcmp(base, known[k].name)) continue;
        if (size != known[k].size) { close(fd); return "has the wrong size (damaged, or not Freedoom 0.13.0)"; }
        /* the whole file once: a few seconds, with a progress bar */
        static uint8_t buf[256 * 1024];
        uint32_t c = 0, done = 0;
        ssize_t r;
        rect(16, 200, 400, 12, 0x303030);
        while ((r = read(fd, buf, sizeof buf)) > 0) {
            c = crc32_buf(c, buf, (size_t)r);
            done += (uint32_t)r;
            rect(16, 200, (int)((uint64_t)400 * done / size), 12, 0x40c040);
        }
        close(fd);
        if (done != size || c != known[k].crc) return "is damaged (CRC-32 does not match Freedoom 0.13.0)";
        return 0;
    }
    close(fd);
    return "is not one of the Freedoom 0.13.0 files";
}

static unsigned mem_available_mb(void)
{
    FILE *f = fopen("/proc/meminfo", "r");
    char k[64];
    unsigned long v = 0, kb = 0;
    if (!f) return 0;
    while (fscanf(f, "%63s %lu kB", k, &v) == 2)
        if (!strcmp(k, "MemAvailable:")) { kb = v; break; }
    fclose(f);
    return (unsigned)(kb / 1024);
}

/* ---------- doomgeneric platform ---------- */
#define KQ 64
static uint16_t kq[KQ];
static unsigned kq_r, kq_w;
static void key(int down, unsigned char k)
{
    if (((kq_w + 1) % KQ) == kq_r) return;
    kq[kq_w] = (uint16_t)(down << 8 | k);
    kq_w = (kq_w + 1) % KQ;
}

static void read_input(void);

int DG_GetKey(int *pressed, unsigned char *k)
{
    if (kq_r == kq_w) read_input();
    if (kq_r == kq_w) return 0;
    *pressed = kq[kq_r] >> 8;
    *k = kq[kq_r] & 0xff;
    kq_r = (kq_r + 1) % KQ;
    return 1;
}

/* touch: a stick from where the finger lands (left), fire (right).
 * Where it lands is taken from the first report after the touch that has
 * a position (a touch controller may first repeat the last position), or
 * after 60 ms without one (the same place as last time). */
static int t_x, t_y, t_down, t_abs, t_was, t_ox, t_oy, t_fire, t_set;
static uint32_t t_ms;
static unsigned held;   /* stick directions now held: bits up down left right run */
static const unsigned char stick_keys[5] = { DK_UP, DK_DOWN, DK_LEFT, DK_RIGHT, DK_RSHIFT };

static void stick(unsigned want)
{
    for (int i = 0; i < 5; i++)
        if ((want ^ held) & (1u << i)) key(!!(want & (1u << i)), stick_keys[i]);
    held = want;
}

static void touch_frame(int abs_now)
{
    int vx = t_y, vy = 239 - t_x;           /* panel -> sideways view */
    if (t_down && !t_was) { t_set = 0; t_ms = DG_GetTicksMs(); abs_now = 0; }
    if (t_down && !t_set && (abs_now || DG_GetTicksMs() - t_ms >= 60)) {
        t_set = 1;
        t_ox = vx; t_oy = vy;
        t_fire = vx >= VW * 2 / 3;
        if (t_fire) { key(1, DK_FIRE); key(1, DK_ENTER); }
    }
    if (t_down && t_set && !t_fire) {
        int dx = vx - t_ox, dy = vy - t_oy, ad = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
        unsigned w = 0;
        if (dy < -14) w |= 1;
        if (dy > 14) w |= 2;
        if (dx < -14) w |= 4;
        if (dx > 14) w |= 8;
        if (ad > 56) w |= 16;
        stick(w);
    }
    if (!t_down && t_was) {
        if (t_fire) { key(0, DK_FIRE); key(0, DK_ENTER); }
        else stick(0);
        t_fire = 0;
        t_set = 0;
    }
    t_was = t_down;
}

static void read_input(void)
{
    struct input_event e;
    static int weapon = 1;
    while (ts >= 0 && read(ts, &e, sizeof e) == sizeof e) {
        if (e.type == EV_ABS && e.code == ABS_X) { t_x = e.value; t_abs = 1; }
        if (e.type == EV_ABS && e.code == ABS_Y) { t_y = e.value; t_abs = 1; }
        if (e.type == EV_KEY && e.code == BTN_TOUCH) t_down = e.value;
        if (e.type == EV_SYN) { touch_frame(t_abs); t_abs = 0; }
    }
    if (t_down && !t_set) touch_frame(0);   /* the 60 ms case */
    while (bt >= 0 && read(bt, &e, sizeof e) == sizeof e) {
        if (e.type != EV_KEY || e.value == 2) continue;
        int d = e.value;
        switch (e.code) {
        case KEY_PLAYPAUSE:  key(d, DK_FIRE); key(d, DK_ENTER); break;
        case KEY_VOLUMEUP:   key(d, DK_USE); key(d, 'y'); break;
        case KEY_VOLUMEDOWN:
            if (d) weapon = weapon % 7 + 1;
            key(d, (unsigned char)('0' + weapon));
            break;
        case KEY_POWER:      key(d, DK_ESCAPE); break;
        case KEY_HOME:       key(d, DK_TAB); break;
        }
    }
}

void DG_Init(void)
{
    for (int x = 0; x < GW; x++) sx_tab[x] = (uint16_t)(x * 320 / GW);
    for (int y = 0; y < VH; y++) sy_tab[y] = (uint16_t)(y * 200 / VH);
    rect(0, 0, VW, VH, 0x000000);
}

void DG_DrawFrame(void)
{
    frames++;
    read_input();
    for (int x = 0; x < GW; x++) {
        uint32_t *col = fb + (GX + x) * fb_stride + 239;
        const uint32_t *src = DG_ScreenBuffer + sx_tab[x];
        for (int y = 0; y < VH; y++)
            col[-y] = src[sy_tab[y] * 320] | 0xff000000u;
    }
}

void DG_SleepMs(uint32_t ms) { usleep(ms * 1000u); }

uint32_t DG_GetTicksMs(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}

void DG_SetWindowTitle(const char *title) { (void)title; }

/* ---------- start ---------- */
static int open_by_name(const char *want)
{
    char path[32], name[64];
    for (int i = 0; i < 8; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        name[0] = 0;
        ioctl(fd, EVIOCGNAME(sizeof name), name);
        if (strstr(name, want)) return fd;
        close(fd);
    }
    return -1;
}

int main(int argc, char **argv)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fbfd = open("/dev/fb0", O_RDWR);
    if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f) ||
        v.xres != 240 || v.yres != 432 || v.bits_per_pixel != 32) {
        fprintf(stderr, "doom: no 240 x 432 screen\n");
        return 1;
    }
    fb = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fb == MAP_FAILED) { perror("doom: mmap"); return 1; }
    fb_stride = (int)(f.line_length / 4);
    ts = open_by_name("touch");
    bt = open_by_name("buttons");

    FILE *pf = fopen("/tmp/term.pid", "r");
    if (pf) { if (fscanf(pf, "%d", &term_pid) != 1) term_pid = 0; fclose(pf); }
    setvbuf(stdout, NULL, _IOLBF, 0);
    term_signal(SIGUSR1);               /* term stops drawing */
    usleep(100000);
    tty = open("/dev/tty1", O_RDWR);
    if (tty >= 0) {
        int m = KD_TEXT;
        if (!ioctl(tty, KDGETMODE, &m)) tty_mode = m;
        ioctl(tty, KDSETMODE, KD_GRAPHICS);
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGHUP, on_signal);

    /* the WAD */
    const char *wad = NULL;
    int own = 0;
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "-iwad")) { wad = argv[i + 1]; own = 1; }
    static const char *const tries[] = { WAD_DIR "/freedoom1.wad", WAD_DIR "/freedoom2.wad" };
    for (unsigned i = 0; !wad && i < 2; i++)
        if (!access(tries[i], F_OK)) wad = tries[i];
    if (!wad) {
        screen(0xffb000, "No Doom WAD", "Doom needs the Freedoom game data on the iPod:\n\n"
               "  Apps/Data/Doom/freedoom1.wad\n  (or freedoom2.wad)\n\n"
               "Copy it there from the kit (copy route),\nthen start doom again.\n\n%s\n\n"
               "Press any button.",
               access("/mnt/ipod", F_OK) || access("/mnt/ipod/Apps", F_OK) ?
               "(The iPod's files are not available in Linux.)" : "");
        stop_with();
    }
    screen(0x40c040, "Doom", "Checking %s ...", wad);
    uint32_t t0 = DG_GetTicksMs();
    const char *why = check_wad(wad, own);
    printf("doom: %s checked in %u ms: %s\n", wad, DG_GetTicksMs() - t0, why ? why : "good");
    if (why) {
        screen(0xff4040, "WAD file damaged", "%s\n%s.\n\n"
               "Copy freedoom1.wad from the kit again.\nNothing was changed on the iPod.\n\n"
               "Press any button.", wad, why);
        stop_with();
    }

    /* memory: Doom's own memory plus the rest */
    unsigned avail = mem_available_mb(), need = ZONE_MB + EXTRA_MB;
    if (avail < need) {
        screen(0xffb000, "Not enough memory", "Free memory: %u MB\nDoom needs:  %u MB\n\n"
               "Close other programs (or restart Linux)\nand try again.\n\nPress any button.",
               avail, need);
        stop_with();
    }

    /* settings and saved games in memory only */
    mkdir("/tmp/doom", 0755);
    if (chdir("/tmp/doom")) { }
    setenv("HOME", "/tmp/doom", 1);
    setenv("DOOMWADDIR", "/tmp/doom", 1);
    if (!freopen(err_path, "w", stderr)) { }
    setvbuf(stderr, NULL, _IONBF, 0);

    static char *dargv[32];
    static char mb[8];
    int n = 0;
    dargv[n++] = argv[0];
    if (!own) { dargv[n++] = "-iwad"; dargv[n++] = (char *)wad; }
    snprintf(mb, sizeof mb, "%d", ZONE_MB);
    dargv[n++] = "-mb";
    dargv[n++] = mb;
    for (int i = 1; i < argc && n < 31; i++) dargv[n++] = argv[i];
    dargv[n] = NULL;
    atexit(on_doom_exit);
    start_ms = DG_GetTicksMs();
    doomgeneric_Create(n, dargv);
    for (;;) doomgeneric_Tick();
}
