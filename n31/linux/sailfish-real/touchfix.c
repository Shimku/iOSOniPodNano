/* nano-touchfix: LD_PRELOAD for Qt 5.2 eglfs on the iPod nano 7G.
 * Jolla's Qt 5.2 reads touch screens through mtdev, which only takes multi-touch devices.
 * The nano's touch driver is single-touch (ABS_X, ABS_Y, BTN_TOUCH), so Qt saw a 0..0 range.
 * This shim makes the touch device look like a type A multi-touch device to mtdev and Qt:
 * ABS_X/Y become ABS_MT_POSITION_X/Y, each touching frame gets a SYN_MT_REPORT.
 * It also limits malloc to one arena (saves RAM; NANO_KEEP_ARENAS=1 turns that off).
 * Device: $NANO_TOUCH_DEV (default /dev/input/event1). Licence: MIT, Nikita Shimkus. */
#define _GNU_SOURCE
#include <dlfcn.h>
#define O_CREAT 0100
typedef unsigned int mode_t;
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <stdio.h>
#include <malloc.h>
static int dbg = -1;
#define D(...) do { if (dbg < 0) dbg = getenv("NANO_TOUCH_DEBUG") != 0; if (dbg) fprintf(stderr, "touchfix: " __VA_ARGS__); } while (0)

static int tfd = -1, down = 0, cx = 0, cy = 0;
static struct input_event q[256];
static int qn = 0, qh = 0;

static const char *dev(void) { const char *d = getenv("NANO_TOUCH_DEV"); return d ? d : "/dev/input/event1"; }

static void opened(int fd, const char *p) {
    struct input_absinfo ai; static int (*rio)(int, unsigned long, ...);
    if (!rio) rio = dlsym(RTLD_NEXT, "ioctl");
    tfd = fd; qn = qh = 0; down = 0;
    if (rio(fd, EVIOCGABS(ABS_X), &ai) >= 0) cx = ai.value;
    if (rio(fd, EVIOCGABS(ABS_Y), &ai) >= 0) cy = ai.value;
    D("open %s fd %d at %d,%d\n", p, fd, cx, cy);
}

#define OPENWRAP(name) \
int name(const char *p, int fl, ...) { \
    static int (*real)(const char *, int, ...); mode_t m = 0; \
    if (!real) real = dlsym(RTLD_NEXT, #name); \
    if (fl & O_CREAT) { va_list a; va_start(a, fl); m = va_arg(a, int); va_end(a); } \
    int fd = real(p, fl, m); \
    if (fd >= 0 && p && !strcmp(p, dev())) opened(fd, p); \
    return fd; }
OPENWRAP(open)
OPENWRAP(open64)

int close(int fd) {
    static int (*real)(int); if (!real) real = dlsym(RTLD_NEXT, "close");
    if (fd == tfd) tfd = -1;
    return real(fd);
}

int ioctl(int fd, unsigned long req, ...) {
    static int (*real)(int, unsigned long, ...); if (!real) real = dlsym(RTLD_NEXT, "ioctl");
    va_list a; va_start(a, req); void *arg = va_arg(a, void *); va_end(a);
    if (fd == tfd) {
        D("ioctl %08lx\n", req);
        if (req == EVIOCGABS(ABS_MT_POSITION_X)) return real(fd, EVIOCGABS(ABS_X), arg);
        if (req == EVIOCGABS(ABS_MT_POSITION_Y)) return real(fd, EVIOCGABS(ABS_Y), arg);
        int r = real(fd, req, arg);
        if (r >= 0 && _IOC_TYPE(req) == 'E' && _IOC_NR(req) == 0x20 + EV_ABS && _IOC_DIR(req) == _IOC_READ) {
            unsigned char *b = arg; unsigned n = _IOC_SIZE(req);
            if (ABS_MT_POSITION_Y / 8 < n) { b[ABS_MT_POSITION_X / 8] |= 1 << (ABS_MT_POSITION_X % 8); b[ABS_MT_POSITION_Y / 8] |= 1 << (ABS_MT_POSITION_Y % 8); }
        }
        return r;
    }
    return real(fd, req, arg);
}

static void push(struct input_event *e) { if (qn < 256) q[(qh + qn++) % 256] = *e; }

ssize_t read(int fd, void *buf, size_t len) {
    static ssize_t (*real)(int, void *, size_t); if (!real) real = dlsym(RTLD_NEXT, "read");
    if (fd != tfd || len < sizeof(struct input_event)) return real(fd, buf, len);
    if (!qn) {
        struct input_event in[32];
        ssize_t r = real(fd, in, sizeof in);
        if (r <= 0) return r;
        for (int i = 0; i < r / (ssize_t)sizeof *in; i++) {
            struct input_event e = in[i];
            D("ev %d %d %d\n", e.type, e.code, e.value);
            /* type A frames need every axis in every contact, so keep the last X/Y and send both */
            if (e.type == EV_ABS && e.code == ABS_X) { cx = e.value; continue; }
            if (e.type == EV_ABS && e.code == ABS_Y) { cy = e.value; continue; }
            if (e.type == EV_KEY && e.code == BTN_TOUCH) down = e.value;
            if (e.type == EV_SYN && e.code == SYN_REPORT && down) {
                struct input_event m = e;
                m.type = EV_ABS; m.code = ABS_MT_POSITION_X; m.value = cx; push(&m);
                m.code = ABS_MT_POSITION_Y; m.value = cy; push(&m);
                m.type = EV_SYN; m.code = SYN_MT_REPORT; m.value = 0; push(&m);
            }
            push(&e);
        }
    }
    size_t n = 0, max = len / sizeof(struct input_event);
    struct input_event *o = buf;
    while (qn && n < max) { o[n++] = q[qh]; qh = (qh + 1) % 256; qn--; }
    return n * sizeof(struct input_event);
}

/* glibc gives each thread its own 1 MB malloc arena (ten in lipstick, measured); one arena is enough here */
__attribute__((constructor)) static void one_arena(void) {
    if (!getenv("NANO_KEEP_ARENAS")) { mallopt(-8 /* M_ARENA_MAX */, 1); }
}
