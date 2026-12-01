// SPDX-License-Identifier: GPL-2.0
/*
 * term: a shell on the iPod nano's screen with an on-screen keyboard, so
 * Linux can be used without a serial cable.
 *
 * Sideways, like Tiny LLM's keyboard: drawn for the iPod held on its side
 * with Home on the right, so the keyboard gets the full 432 px width. Logical
 * view 432 x 240; view (x, y) is panel (239 - y, x). The top part is a small
 * terminal (54 x 11 characters, 8 x 8 font from the kernel, GPL-2.0), the
 * bottom four rows are the keyboard, with three layers (letters, 123, #+=).
 * Shift and Ctrl apply to the next key (Shift twice: caps lock).
 *
 * Buttons: Volume +/- = scroll the text back and forward (500 lines kept;
 * the "up"/"dn" keys on the 123 and #+= layers are shell history),
 * Play/Pause = Enter, Power = hide or show the keyboard (26 lines of
 * terminal). Started from the home screen, Home or the "back" key goes
 * back to it; held 2 s, Home is the kernel's way back to the iPod.
 *
 * Drawing goes to a back buffer that is copied to the screen in one go:
 * the panel reads the framebuffer on its own clock (mach-nano7/lcd.c), and
 * drawing in place let it catch half-drawn frames (black slices of
 * cleared text).
 *
 * The shell runs on a pseudo terminal; term understands the few VT100
 * sequences busybox's shell and tools use. SIGUSR1 pauses term (stops
 * drawing and reading input) and SIGUSR2 resumes it; paint uses this.
 * Built with musl into the initramfs.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "font8x8.h"

#define VW 432
#define VH 240
#define ROW_H 34
#define KB_Y (VH - 4 * ROW_H)
#define LINE_H 9
#define COLS 54
#define ROWS_MAX 26

static unsigned *fb, *fb_screen;	/* fb: the back buffer */
static int fb_stride;
static size_t fb_bytes;
static int drawn;

static void flush(void)
{
    if (drawn) memcpy(fb_screen, fb, fb_bytes);
    drawn = 0;
}
static volatile sig_atomic_t paused, resumed;

/* ---------- drawing in the sideways view ---------- */
static inline void px(int x, int y, unsigned c)
{
    if ((unsigned)x < VW && (unsigned)y < VH)
        fb[x * fb_stride + (239 - y)] = c;
}

static void rect(int x, int y, int w, int h, unsigned c)
{
    for (int i = x; i < x + w; i++) {
        if ((unsigned)i >= VW) continue;
        unsigned *col = fb + i * fb_stride;
        for (int j = y; j < y + h; j++)
            if ((unsigned)j < VH) col[239 - j] = c;
    }
}

static void glyph(int x, int y, unsigned char ch, int scale, unsigned fg, unsigned bg)
{
    const unsigned char *g = font8x8 + ch * 8;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            unsigned col = (g[r] & (0x80 >> c)) ? fg : bg;
            if (col == 1) continue;     /* 1: transparent */
            for (int a = 0; a < scale; a++)
                for (int b = 0; b < scale; b++)
                    px(x + c * scale + b, y + r * scale + a, col);
        }
}

static void text(int x, int y, const char *s, int scale, unsigned fg)
{
    for (; *s; s++, x += 8 * scale) glyph(x, y, (unsigned char)*s, scale, fg, 1);
}

/* ---------- terminal ---------- */
#define C_BG   0xff0b0f14u
#define C_FG   0xffd0d7deu
#define C_CUR  0xff58a6ffu
static char grid[ROWS_MAX][COLS];
static int rows = 11, cx, cy, dirty_term = 1;
/* scrollback: lines that went off the top, and how far back the view is */
#define HIST 500
static char hist[HIST][COLS];
static int hist_n, hist_head, back_lines;

static void scroll_up(void)
{
    memcpy(hist[hist_head], grid[0], COLS);
    hist_head = (hist_head + 1) % HIST;
    if (hist_n < HIST) hist_n++;
    if (back_lines && back_lines < hist_n) back_lines++;	/* keep the view still */
    memmove(grid[0], grid[1], (size_t)(rows - 1) * COLS);
    memset(grid[rows - 1], ' ', COLS);
}

static void newline(void)
{
    if (++cy >= rows) { cy = rows - 1; scroll_up(); }
}

static void put_char(char c)
{
    if (cx >= COLS) { cx = 0; newline(); }
    grid[cy][cx++] = c;
}

static int master = -1;

static void reply(const char *s) { if (write(master, s, strlen(s)) < 0) { } }

/* VT100 subset: CSI A B C D G H f J K P @ d m n, ESC c */
static int esc_state, esc_n, esc_p[4];
static void term_byte(unsigned char b)
{
    dirty_term = 1;
    if (esc_state == 1) {
        if (b == '[') { esc_state = 2; esc_n = 0; memset(esc_p, 0, sizeof esc_p); return; }
        if (b == 'c') { memset(grid, ' ', sizeof grid); cx = cy = 0; }
        esc_state = 0;
        return;
    }
    if (esc_state == 2) {
        if (b == '?' ) return;
        if (b >= '0' && b <= '9') { esc_p[esc_n] = esc_p[esc_n] * 10 + (b - '0'); return; }
        if (b == ';') { if (esc_n < 3) esc_n++; return; }
        int n = esc_p[0] ? esc_p[0] : 1;
        switch (b) {
        case 'A': cy -= n; break;
        case 'B': cy += n; break;
        case 'C': cx += n; break;
        case 'D': cx -= n; break;
        case 'G': cx = n - 1; break;
        case 'd': cy = n - 1; break;
        case 'H': case 'f': cy = (esc_p[0] ? esc_p[0] : 1) - 1; cx = (esc_p[1] ? esc_p[1] : 1) - 1; break;
        case 'J':
            if (esc_p[0] == 2) memset(grid, ' ', sizeof grid);
            else if (esc_p[0] == 0 && cy < rows) {
                memset(&grid[cy][cx < COLS ? cx : COLS], ' ', (size_t)(COLS - (cx < COLS ? cx : COLS)));
                for (int r = cy + 1; r < rows; r++) memset(grid[r], ' ', COLS);
            }
            break;
        case 'K': {
            int a = esc_p[0] == 0 ? cx : 0, e = esc_p[0] == 1 ? cx + 1 : COLS;
            if (a < COLS) memset(&grid[cy][a], ' ', (size_t)((e > COLS ? COLS : e) - a));
            break;
        }
        case 'P':
            if (cx < COLS) {
                int k = n > COLS - cx ? COLS - cx : n;
                memmove(&grid[cy][cx], &grid[cy][cx + k], (size_t)(COLS - cx - k));
                memset(&grid[cy][COLS - k], ' ', (size_t)k);
            }
            break;
        case '@':
            if (cx < COLS) {
                int k = n > COLS - cx ? COLS - cx : n;
                memmove(&grid[cy][cx + k], &grid[cy][cx], (size_t)(COLS - cx - k));
                memset(&grid[cy][cx], ' ', (size_t)k);
            }
            break;
        case 'n':
            if (esc_p[0] == 6) {
                char r[32];
                snprintf(r, sizeof r, "\033[%d;%dR", cy + 1, cx + 1);
                reply(r);
            }
            break;
        default: break;     /* m (colours), h, l, r ...: ignored */
        }
        if (cx < 0) cx = 0;
        if (cx > COLS) cx = COLS;
        if (cy < 0) cy = 0;
        if (cy >= rows) cy = rows - 1;
        esc_state = 0;
        return;
    }
    switch (b) {
    case 0x1b: esc_state = 1; break;
    case '\r': cx = 0; break;
    case '\n': newline(); break;
    case '\b': if (cx > 0) cx--; break;
    case '\t': do put_char(' '); while (cx % 8 && cx < COLS); break;
    case 0x07: break;
    default:
        if (b >= 0x20 && b < 0x7f) put_char((char)b);
        else if (b >= 0xc0) put_char('?');      /* first byte of UTF-8 */
        break;
    }
}

static int term_y0(void) { return 2; }

static void draw_term(int blink)
{
    int h = rows * LINE_H + 4;
    rect(0, 0, VW, h, C_BG);
    drawn = 1;
    if (back_lines > hist_n) back_lines = hist_n;
    for (int r = 0; r < rows; r++) {
        int v = r - back_lines;		/* < 0: from the scrollback */
        const char *line = v >= 0 ? grid[v] : hist[(hist_head + HIST + v) % HIST];
        for (int c = 0; c < COLS; c++)
            if (line[c] != ' ')
                glyph(c * 8, term_y0() + r * LINE_H, (unsigned char)line[c], 1, C_FG, 1);
    }
    if (back_lines) {
        char m[40];
        snprintf(m, sizeof m, " %d lines back, Vol -: on ", back_lines);
        int w = 8 * (int)strlen(m);
        rect(VW - w, term_y0(), w, 8, C_CUR);
        text(VW - w, term_y0(), m, 1, C_BG);
        return;
    }
    if (blink) {
        int x = (cx < COLS ? cx : COLS - 1) * 8;
        rect(x, term_y0() + cy * LINE_H, 8, 8, C_CUR);
        if (cx < COLS && grid[cy][cx] != ' ')
            glyph(x, term_y0() + cy * LINE_H, (unsigned char)grid[cy][cx], 1, C_BG, 1);
    }
}

/* ---------- keyboard ---------- */
enum { K_CHAR, K_SHIFT, K_CTRL, K_DEL, K_ENTER, K_SPACE, K_TAB, K_ESC,
       K_UP, K_DOWN, K_LEFT, K_RIGHT, K_L123, K_LABC, K_LSYM, K_BACK };
struct key { const char *label; int kind; char ch; int w; };
#define C(c) { 0, K_CHAR, c, 2 }
static const struct key L0[4][12] = {
    { C('q'), C('w'), C('e'), C('r'), C('t'), C('y'), C('u'), C('i'), C('o'), C('p') },
    { C('a'), C('s'), C('d'), C('f'), C('g'), C('h'), C('j'), C('k'), C('l'), C('-') },
    { { "shift", K_SHIFT, 0, 3 }, C('z'), C('x'), C('c'), C('v'), C('b'), C('n'), C('m'), { "del", K_DEL, 0, 3 } },
    { { "123", K_L123, 0, 3 }, { "ctrl", K_CTRL, 0, 3 }, { "space", K_SPACE, 0, 4 }, C('.'), C('/'), { "enter", K_ENTER, 0, 4 }, { "back", K_BACK, 0, 2 } },
};
static const struct key L1[4][12] = {
    { C('1'), C('2'), C('3'), C('4'), C('5'), C('6'), C('7'), C('8'), C('9'), C('0') },
    { C('|'), C('>'), C('<'), C('&'), C(';'), C(':'), C('$'), C('"'), C('\''), C('=') },
    { { "#+=", K_LSYM, 0, 3 }, C('*'), C('('), C(')'), C('~'), C('_'), C('#'), C('!'), { "del", K_DEL, 0, 3 } },
    { { "abc", K_LABC, 0, 3 }, { "ctrl", K_CTRL, 0, 3 }, { "space", K_SPACE, 0, 4 }, { "up", K_UP, 0, 2 }, { "dn", K_DOWN, 0, 2 }, { "enter", K_ENTER, 0, 4 }, { "back", K_BACK, 0, 2 } },
};
static const struct key L2[4][12] = {
    { C('['), C(']'), C('{'), C('}'), C('%'), C('^'), C('+'), C('@'), C('?'), C(',') },
    { C('\\'), C('`'), { "tab", K_TAB, 0, 2 }, { "esc", K_ESC, 0, 2 }, { "<", K_LEFT, 0, 2 }, { ">", K_RIGHT, 0, 2 }, { "up", K_UP, 0, 2 }, { "dn", K_DOWN, 0, 2 }, C('-'), C('/') },
    { { "123", K_L123, 0, 3 }, C('.'), C(','), C('!'), C('?'), C('\''), C('"'), C('_'), { "del", K_DEL, 0, 3 } },
    { { "abc", K_LABC, 0, 3 }, { "ctrl", K_CTRL, 0, 3 }, { "space", K_SPACE, 0, 4 }, C('|'), C('>'), { "enter", K_ENTER, 0, 4 }, { "back", K_BACK, 0, 2 } },
};
static const struct key (*const layers[3])[12] = { L0, L1, L2 };
static int back_pressed;
static int layer, shift, caps, ctrl, kb_shown = 1, pressed_r = -1, pressed_i = -1, dirty_kb = 1;

static void key_box(int r, int i, int *x, int *w)
{
    const struct key *row = layers[layer][r];
    int u = 0;
    for (int k = 0; k < i; k++) u += row[k].w;
    *x = u * VW / 20;
    *w = (u + row[i].w) * VW / 20 - *x;
}

static int nkeys(int r)
{
    int n = 0;
    while (n < 12 && layers[layer][r][n].w) n++;
    return n;
}

static void draw_kb(void)
{
    rect(0, KB_Y - 2, VW, VH - KB_Y + 2, 0xff1c2128u);
    drawn = 1;
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < nkeys(r); i++) {
            const struct key *k = &layers[layer][r][i];
            int x, w, y = KB_Y + r * ROW_H;
            key_box(r, i, &x, &w);
            int lit = (r == pressed_r && i == pressed_i) || (k->kind == K_SHIFT && (shift || caps)) ||
                      (k->kind == K_CTRL && ctrl);
            unsigned c = lit ? 0xff58a6ffu : (k->kind == K_CHAR ? 0xff30363du : 0xff21262du);
            if (k->kind == K_ENTER && !lit) c = 0xff238636u;
            if (k->kind == K_BACK && !lit) c = 0xff8b2c2cu;
            rect(x + 2, y + 2, w - 4, ROW_H - 4, c);
            if (k->kind == K_CHAR) {
                char ch = k->ch;
                if ((shift || caps) && ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
                glyph(x + (w - 16) / 2, y + (ROW_H - 16) / 2, (unsigned char)ch, 2, 0xffffffffu, 1);
            } else {
                const char *l = k->kind == K_SHIFT && caps ? "CAPS" : k->label;
                text(x + (w - 8 * (int)strlen(l)) / 2, y + (ROW_H - 8) / 2, l, 1, 0xffffffffu);
            }
        }
}

static void send(const char *s, size_t n) { if (write(master, s, n) < 0) { } }

static void press(const struct key *k)
{
    char c;
    switch (k->kind) {
    case K_CHAR:
        c = k->ch;
        if ((shift || caps) && c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (ctrl) { c = (char)(c & 0x1f); ctrl = 0; }
        send(&c, 1);
        shift = 0;
        break;
    case K_SHIFT: if (caps) caps = 0; else if (shift) { shift = 0; caps = 1; } else shift = 1; break;
    case K_CTRL: ctrl = !ctrl; break;
    case K_DEL: send("\x7f", 1); break;
    case K_ENTER: send("\r", 1); break;
    case K_SPACE: send(" ", 1); break;
    case K_TAB: send("\t", 1); break;
    case K_ESC: send("\033", 1); break;
    case K_UP: send("\033[A", 3); break;
    case K_DOWN: send("\033[B", 3); break;
    case K_LEFT: send("\033[D", 3); break;
    case K_RIGHT: send("\033[C", 3); break;
    case K_L123: layer = 1; break;
    case K_LABC: layer = 0; break;
    case K_LSYM: layer = 2; break;
    case K_BACK: back_pressed = 1; break;
    }
    if (k->kind != K_BACK && back_lines) { back_lines = 0; dirty_term = 1; }  /* typing: back to the end */
    dirty_kb = 1;
}

static int key_at(int x, int y, int *rr, int *ii)
{
    if (!kb_shown || y < KB_Y) return 0;
    int r = (y - KB_Y) / ROW_H;
    if (r > 3) r = 3;
    for (int i = 0; i < nkeys(r); i++) {
        int kx, kw;
        key_box(r, i, &kx, &kw);
        if (x >= kx && x < kx + kw) { *rr = r; *ii = i; return 1; }
    }
    return 0;
}

/* ---------- setup ---------- */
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

static void set_rows(int n)
{
    struct winsize ws = { 0 };
    if (n < rows && cy >= n) {          /* keep the cursor line visible */
        int d = cy - n + 1;
        memmove(grid[0], grid[d], (size_t)(rows - d) * COLS);
        cy -= d;
    }
    for (int r = rows; r < n; r++) memset(grid[r], ' ', COLS);
    rows = n;
    ws.ws_row = (unsigned short)rows;
    ws.ws_col = COLS;
    ioctl(master, TIOCSWINSZ, &ws);
    dirty_term = dirty_kb = 1;
}

static void on_sig(int s) { if (s == SIGUSR1) paused = 1; else { paused = 0; resumed = 1; } }

static unsigned long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned long)t.tv_sec * 1000ul + (unsigned long)(t.tv_nsec / 1000000);
}

int main(int argc, char **argv)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fbfd = open("/dev/fb0", O_RDWR);
    if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f) ||
        v.xres != 240 || v.yres != 432 || v.bits_per_pixel != 32) {
        fprintf(stderr, "term: no 240x432 framebuffer\n");
        return 1;
    }
    fb_stride = (int)(f.line_length / 4);
    fb_screen = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fb_screen == MAP_FAILED) { perror("term: mmap"); return 1; }
    fb_bytes = (size_t)fb_stride * 4 * 432;
    fb = malloc(fb_bytes);
    if (!fb) { perror("term: memory"); return 1; }
    memcpy(fb, fb_screen, fb_bytes);
    int ts = open_by_name("touch"), bt = open_by_name("buttons");
    if (ts < 0) { fprintf(stderr, "term: no touch screen\n"); return 1; }
    int tty = open("/dev/tty1", O_RDWR);
    if (tty >= 0) ioctl(tty, KDSETMODE, KD_GRAPHICS);    /* the text console stops drawing */

    master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) || unlockpt(master)) { perror("term: pty"); return 1; }
    memset(grid, ' ', sizeof grid);
    set_rows(11);
    pid_t child = fork();
    if (child == 0) {
        setsid();
        int s = open(ptsname(master), O_RDWR);
        if (s < 0) _exit(1);
        ioctl(s, TIOCSCTTY, 0);
        dup2(s, 0); dup2(s, 1); dup2(s, 2);
        if (s > 2) close(s);
        close(master);
        /* started in the background by init, which leaves SIGINT and
         * SIGQUIT ignored; the shell and its commands need them (Ctrl-C) */
        static const int sigs[] = { SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU, SIGHUP, SIGPIPE };
        for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) signal(sigs[i], SIG_DFL);
        setenv("TERM", "vt100", 1);
        if (argc > 1) execvp(argv[1], argv + 1);
        execl("/bin/sh", "-sh", (char *)0);
        _exit(127);
    }
    signal(SIGUSR1, on_sig);
    signal(SIGUSR2, on_sig);
    FILE *pf = fopen("/tmp/term.pid", "w");
    if (pf) { fprintf(pf, "%d\n", getpid()); fclose(pf); }

    /* started from the launcher: Home goes back to it */
    int home_exits = getenv("TERM_HOME_EXITS") != NULL, quit = 0;
    int tx = 0, ty = 0, down = 0, was_down = 0, blink = 1;
    unsigned long blink_at = now_ms(), held_since = 0, repeat_at = 0;
    for (;;) {
        struct pollfd p[3] = { { master, POLLIN, 0 }, { ts, POLLIN, 0 }, { bt, POLLIN, 0 } };
        int n = poll(p, bt >= 0 ? 3 : 2, 40);
        if (n < 0 && errno != EINTR) break;
        if (resumed) {
            /* drop what was queued while paused (e.g. the Power press
             * that ended paint) */
            struct input_event junk;
            while (read(ts, &junk, sizeof junk) == sizeof junk) { }
            while (bt >= 0 && read(bt, &junk, sizeof junk) == sizeof junk) { }
            resumed = 0;
            down = was_down = 0;
            pressed_r = pressed_i = -1;
            dirty_term = dirty_kb = 1;
            continue;
        }
        if (p[0].revents & (POLLHUP | POLLERR)) break;
        if (p[0].revents & POLLIN) {
            unsigned char buf[512];
            ssize_t k = read(master, buf, sizeof buf);
            if (k <= 0) break;
            for (ssize_t i = 0; i < k; i++) term_byte(buf[i]);
        }
        struct input_event e;
        while (n > 0 && (p[1].revents & POLLIN) && read(ts, &e, sizeof e) == sizeof e) {
            if (e.type == EV_ABS && e.code == ABS_X) tx = e.value;
            if (e.type == EV_ABS && e.code == ABS_Y) ty = e.value;
            if (e.type == EV_KEY && e.code == BTN_TOUCH) down = e.value;
            if (e.type != EV_SYN || paused) continue;
            int vx = ty, vy = 239 - tx, r, i;    /* panel -> sideways view */
            if (down && !was_down) {
                if (key_at(vx, vy, &r, &i)) { pressed_r = r; pressed_i = i; held_since = now_ms(); repeat_at = held_since + 500; }
                dirty_kb = 1;
            } else if (!down && was_down) {
                if (pressed_r >= 0 && key_at(vx, vy, &r, &i) && r == pressed_r && i == pressed_i &&
                    !(layers[layer][r][i].kind == K_DEL && repeat_at > held_since + 500))
                    press(&layers[layer][r][i]);
                pressed_r = pressed_i = -1;
                dirty_kb = 1;
            }
            was_down = down;
        }
        while (bt >= 0 && n > 0 && (p[2].revents & POLLIN) && read(bt, &e, sizeof e) == sizeof e) {
            if (e.type != EV_KEY || e.value != 1 || paused) continue;
            /* Volume: scroll back and forward (5 lines a press) */
            if (e.code == KEY_VOLUMEUP && back_lines < hist_n) {
                back_lines = back_lines + 5 < hist_n ? back_lines + 5 : hist_n;
                dirty_term = 1;
            }
            if (e.code == KEY_VOLUMEDOWN && back_lines) {
                back_lines = back_lines > 5 ? back_lines - 5 : 0;
                dirty_term = 1;
            }
            if (e.code == KEY_PLAYPAUSE) send("\r", 1);
            if (e.code == KEY_POWER) { kb_shown = !kb_shown; set_rows(kb_shown ? 11 : ROWS_MAX); }
            if (e.code == KEY_HOME && home_exits) quit = 1;
        }
        if (back_pressed && home_exits) quit = 1;
        back_pressed = 0;
        if (quit) break;
        /* DEL repeats while held */
        if (pressed_r >= 0 && layers[layer][pressed_r][pressed_i].kind == K_DEL && now_ms() >= repeat_at) {
            send("\x7f", 1);
            repeat_at = now_ms() + 90;
        }
        if (now_ms() - blink_at >= 500) { blink = !blink; blink_at = now_ms(); dirty_term = 1; }
        if (paused) continue;
        if (dirty_term) { draw_term(blink); dirty_term = 0; }
        if (dirty_kb && kb_shown) { draw_kb(); dirty_kb = 0; }
        flush();
    }
    if (quit) {
        fprintf(stderr, "term: Home: back\n");
        kill(child, SIGHUP);
        waitpid(child, 0, 0);
    } else {
        /* the program ended by itself: say how, and if it was not a
         * normal end, show it on the screen for 3 s before going back */
        int st = 0;
        char msg[96];

        if (waitpid(child, &st, 0) != child) st = 0;
        if (WIFSIGNALED(st))
            snprintf(msg, sizeof msg, "%s stopped (signal %d). Going back.", argc > 1 ? argv[1] : "sh", WTERMSIG(st));
        else
            snprintf(msg, sizeof msg, "%s ended (exit %d).", argc > 1 ? argv[1] : "sh", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
        fprintf(stderr, "term: %s\n", msg);
        if (WIFSIGNALED(st) || (WIFEXITED(st) && WEXITSTATUS(st))) {
            const char *m = "\r\n\r\n";
            while (*m) term_byte((unsigned char)*m++);
            for (m = msg; *m; m++) term_byte((unsigned char)*m);
            draw_term(0);
            flush();
            sleep(3);
        }
    }
    /* From the home screen: leave the screen as it is, the launcher takes
     * it back at once; switching the console to text here showed it for a
     * moment (the "command line" flash on the way back). */
    if (tty >= 0 && !home_exits) ioctl(tty, KDSETMODE, KD_TEXT);
    return 0;
}
