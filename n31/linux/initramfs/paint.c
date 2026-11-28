/* paint: draw on the iPod nano screen with a finger (Linux input + fbdev).
 * Finds the touch screen by name among /dev/input/event*, maps /dev/fb0 and
 * draws a dot trail; buttons (Home, Play, Volume) are shown at the bottom.
 * Play clears, Power (or Ctrl-C) ends it. While it runs, term (the
 * on-screen shell) is paused. Built with musl into the initramfs. */
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static unsigned *fb;
static int W, H, S;

static void box(int x, int y, int w, int h, unsigned c)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            if (i >= 0 && j >= 0 && i < W && j < H)
                fb[j * S + i] = c;
}

static int term_pid;

static void term_signal(int sig)
{
    if (term_pid > 0) kill(term_pid, sig);
}

static void on_int(int s)
{
    (void)s;
    term_signal(SIGUSR2);
    _exit(0);
}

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

int main(void)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fd = open("/dev/fb0", O_RDWR);
    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) {
        perror("fb0");
        return 1;
    }
    W = v.xres; H = v.yres; S = f.line_length / 4;
    fb = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fb == MAP_FAILED) { perror("mmap"); return 1; }
    setvbuf(stdout, 0, _IOLBF, 0);
    FILE *pf = fopen("/tmp/term.pid", "r");
    if (pf) { if (fscanf(pf, "%d", &term_pid) != 1) term_pid = 0; fclose(pf); }
    term_signal(SIGUSR1);           /* term stops drawing */
    signal(SIGINT, on_int);
    signal(SIGTERM, on_int);
    usleep(100000);
    int ts = open_by_name("touch"), bt = open_by_name("buttons");
    printf("paint: touch %s, buttons %s\n", ts >= 0 ? "found" : "missing", bt >= 0 ? "found" : "missing");
    box(0, 0, W, H, 0xff101820);
    box(0, H - 24, W, 24, 0xff303840);
    static const unsigned col[] = { 0xffffd040, 0xff40d0ff, 0xffff6080, 0xff80ff80 };
    int x = 0, y = 0, down = 0, c = 0, nb = 0;
    struct pollfd p[2] = { { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
    for (;;) {
        poll(p, 2, -1);
        struct input_event e;
        while (ts >= 0 && read(ts, &e, sizeof e) == sizeof e) {
            if (e.type == EV_ABS && e.code == ABS_X) x = e.value;
            if (e.type == EV_ABS && e.code == ABS_Y) y = e.value;
            if (e.type == EV_KEY && e.code == BTN_TOUCH) { down = e.value; if (!down) c = (c + 1) % 4; }
            if (e.type == EV_SYN && down && y < H - 26) box(x - 3, y - 3, 7, 7, col[c]);
        }
        while (bt >= 0 && read(bt, &e, sizeof e) == sizeof e) {
            if (e.type != EV_KEY || !e.value) continue;
            const char *n = e.code == KEY_HOME ? "Home" : e.code == KEY_PLAYPAUSE ? "Play" :
                            e.code == KEY_VOLUMEUP ? "Vol+" : e.code == KEY_VOLUMEDOWN ? "Vol-" :
                            e.code == KEY_POWER ? "Power" : "?";
            printf("paint: %s pressed\n", n);
            box(4 + (nb % 8) * 29, H - 20, 25, 16, col[nb % 4]);
            nb++;
            if (e.code == KEY_PLAYPAUSE) box(0, 0, W, H - 24, 0xff101820);   /* Play clears */
            if (e.code == KEY_POWER) on_int(0);                               /* Power ends */
        }
    }
}
