/*
 * n31_bluetool.c -- Standalone ARMv6 BlueTool replacement for iPod nano 7G (N31)
 *                   Broadcom BCM2076B1 Bluetooth chip.
 *
 * Uses direct Darwin ARM BSD syscalls (svc #0x80) so it has zero dyld/libSystem
 * dependencies and runs identically on iOS 4.2.1 and iOS 6.1.6.
 *
 * Loads RetailOS's exact 31,103-byte BCM2076B1 PatchRAM from:
 *   /usr/share/firmware/bluetooth/bcm2076b1_patchram.hcd
 * sets BD_ADDR 00:1e:c2:31:07:01 via Broadcom HCI 0xFC01, logs to /var/tmp/bluetool.log.
 */
#include <stdint.h>

#define O_RDONLY   0x0000
#define O_WRONLY   0x0001
#define O_RDWR     0x0002
#define O_NONBLOCK 0x0004
#define O_CREAT    0x0200
#define O_TRUNC    0x0400
#define O_APPEND   0x0008
#define O_NOCTTY   0x20000

#define FIONREAD        0x4004667fUL
#define IOSSIOSPEED     0x80045402UL
#define N31_BT_HI_BAUD  750000u /* Exact 0.00% error on 24 MHz S5L8740 UART1 (div=1), 2x A2DP SBC */

struct timeval_arm {
    int32_t tv_sec;
    int32_t tv_usec;
};

static inline int32_t sys_call4(int32_t num, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3)
{
    register uint32_t r0 __asm__("r0") = a0;
    register uint32_t r1 __asm__("r1") = a1;
    register uint32_t r2 __asm__("r2") = a2;
    register uint32_t r3 __asm__("r3") = a3;
    register int32_t  r12 __asm__("r12") = num;
    uint32_t carry = 0;
    __asm__ volatile(
        "svc #0x80\n"
        "movcc %[c], #0\n"
        "movcs %[c], #1\n"
        : "+r"(r0), [c] "=r"(carry)
        : "r"(r1), "r"(r2), "r"(r3), "r"(r12)
        : "memory", "cc"
    );
    return carry ? -(int32_t)r0 : (int32_t)r0;
}

static inline int32_t sys_call5(int32_t num, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    register uint32_t r0 __asm__("r0") = a0;
    register uint32_t r1 __asm__("r1") = a1;
    register uint32_t r2 __asm__("r2") = a2;
    register uint32_t r3 __asm__("r3") = a3;
    register uint32_t r4 __asm__("r4") = a4;
    register int32_t  r12 __asm__("r12") = num;
    uint32_t carry = 0;
    __asm__ volatile(
        "svc #0x80\n"
        "movcc %[c], #0\n"
        "movcs %[c], #1\n"
        : "+r"(r0), [c] "=r"(carry)
        : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r12)
        : "memory", "cc"
    );
    return carry ? -(int32_t)r0 : (int32_t)r0;
}

static void    sys_exit(int code) { sys_call4(1, (uint32_t)code, 0, 0, 0); for (;;) {} }
static int32_t sys_read(int fd, void *buf, uint32_t n) { return sys_call4(3, (uint32_t)fd, (uint32_t)buf, n, 0); }
static int32_t sys_write(int fd, const void *buf, uint32_t n) { return sys_call4(4, (uint32_t)fd, (uint32_t)buf, n, 0); }
static int32_t sys_open(const char *p, int fl, int mode) { return sys_call4(5, (uint32_t)p, (uint32_t)fl, (uint32_t)mode, 0); }
static int32_t sys_close(int fd) { return sys_call4(6, (uint32_t)fd, 0, 0, 0); }
static int32_t sys_ioctl(int fd, uint32_t req, void *arg) { return sys_call4(54, (uint32_t)fd, req, (uint32_t)arg, 0); }
static void    msleep(uint32_t ms)
{
    struct timeval_arm tv;
    tv.tv_sec  = (int32_t)(ms / 1000u);
    tv.tv_usec = (int32_t)((ms % 1000u) * 1000u);
    (void)sys_call5(93 /* select */, 0, 0, 0, 0, (uint32_t)&tv);
}

static int gLogFd = -1;

static uint32_t slen(const char *s)
{
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

static int streq(const char *a, const char *b)
{
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == *b;
}

static int strhas(const char *hay, const char *ndl)
{
    uint32_t nl = slen(ndl);
    if (!nl) return 1;
    for (uint32_t i = 0; hay[i]; i++) {
        uint32_t j = 0;
        while (j < nl && hay[i + j] == ndl[j]) j++;
        if (j == nl) return 1;
    }
    return 0;
}

static void log_str(const char *s)
{
    if (gLogFd >= 0) (void)sys_write(gLogFd, s, slen(s));
}

static void log_hex(uint32_t v, int digits)
{
    static const char hx[] = "0123456789abcdef";
    char buf[12];
    for (int i = digits - 1; i >= 0; i--) {
        buf[i] = hx[v & 0xfu];
        v >>= 4;
    }
    buf[digits] = 0;
    log_str(buf);
}

static void log_dec(uint32_t v)
{
    char buf[16];
    int i = 0;
    if (v == 0) { log_str("0"); return; }
    while (v > 0 && i < 15) { buf[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    char rev[16];
    for (int j = 0; j < i; j++) rev[j] = buf[i - 1 - j];
    rev[i] = 0;
    log_str(rev);
}

static void drain_rx(int fd)
{
    uint8_t tmp[128];
    for (int i = 0; i < 16; i++) {
        int32_t avail = 0;
        if (sys_ioctl(fd, FIONREAD, &avail) < 0 || avail <= 0) break;
        if (avail > (int32_t)sizeof(tmp)) avail = (int32_t)sizeof(tmp);
        if (sys_read(fd, tmp, (uint32_t)avail) <= 0) break;
    }
}

static int read_exact(int fd, uint8_t *dst, uint32_t want, uint32_t timeout_ms)
{
    uint32_t got = 0;
    uint32_t waited = 0;
    while (got < want) {
        int32_t r = sys_read(fd, dst + got, want - got);
        if (r > 0) {
            got += (uint32_t)r;
            continue;
        }
        if (waited >= timeout_ms) return -1;
        uint32_t step = timeout_ms - waited;
        if (step > 20u) step = 20u;
        uint32_t rfds[4] = { 0, 0, 0, 0 };
        if (fd >= 0 && fd < 128) rfds[fd >> 5] = (1u << (fd & 31));
        struct timeval_arm tv;
        tv.tv_sec  = (int32_t)(step / 1000u);
        tv.tv_usec = (int32_t)((step % 1000u) * 1000u);
        int32_t s = sys_call5(93 /* select */, (uint32_t)(fd + 1), (uint32_t)(uintptr_t)rfds, 0, 0, (uint32_t)(uintptr_t)&tv);
        if (s <= 0) waited += (step < 10u ? 10u : step);
    }
    return (int)got;
}

/* Send an HCI command (pkt[0]=0x01, pkt[1..2]=opcode, pkt[3]=plen, pkt[4..]=payload)
 * and wait for HCI Command Complete (0x04 0x0E) matching opcode. */
static int hci_cmd(int fd, const uint8_t *pkt, uint32_t len, uint8_t *out_rsp, uint32_t out_cap, uint32_t timeout_ms)
{
    uint32_t sent = 0;
    while (sent < len) {
        int32_t w = sys_write(fd, pkt + sent, len - sent);
        if (w <= 0) return -1;
        sent += (uint32_t)w;
    }
    uint8_t op_lo = pkt[1], op_hi = pkt[2];
    uint32_t elapsed = 0;
    while (elapsed < timeout_ms) {
        uint8_t hdr[3];
        if (read_exact(fd, hdr, 1, 20) < 0) { elapsed += 20; continue; }
        if (hdr[0] != 0x04u) continue;
        if (read_exact(fd, hdr + 1, 2, 200) < 0) return -2;
        uint8_t ev_code = hdr[1];
        uint8_t ev_len  = hdr[2];
        uint8_t body[260];
        if (ev_len > 0 && read_exact(fd, body, ev_len, 500) < 0) return -3;
        if (ev_code == 0x0eu && ev_len >= 4u && body[1] == op_lo && body[2] == op_hi) {
            if (out_rsp && out_cap > 0) {
                uint32_t cpy = ev_len < out_cap ? ev_len : out_cap;
                for (uint32_t i = 0; i < cpy; i++) out_rsp[i] = body[i];
            }
            return (int)body[3]; /* HCI status: 0 = success */
        }
    }
    return -4;
}

static uint8_t gHcdBuf[40960];

void _start(void) __attribute__((naked));
void c_main(int argc, char **argv);

void _start(void)
{
    /* On Darwin ARM entry, sp points to argc, sp+4 is argv[0] */
    __asm__ volatile(
        "ldr r0, [sp, #0]\n"
        "add r1, sp, #4\n"
        "bic sp, sp, #7\n"
        "bl _c_main\n"
        "mov r0, #0\n"
        "mov r12, #1\n"
        "svc #0x80\n"
    );
}

void c_main(int argc, char **argv)
{
    gLogFd = sys_open("/var/tmp/bluetool.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
    log_str("N31BlueTool: argv=");
    int skip_init = 0;
    for (int i = 0; i < argc; i++) {
        if (i) log_str(" ");
        log_str(argv[i]);
        if (strhas(argv[i], "deepsleep") || streq(argv[i], "off") || streq(argv[i], "poweroff")) {
            skip_init = 1;
        }
    }
    log_str("\n");

    if (skip_init) {
        log_str("N31BlueTool: deepsleep/off -> ok\n");
        if (gLogFd >= 0) sys_close(gLogFd);
        sys_exit(0);
    }

    int bt_wake_fd = sys_open("/dev/btwake", O_RDWR, 0);
    int fd = sys_open("/dev/cu.bluetooth", O_RDWR | O_NOCTTY | O_NONBLOCK, 0);
    if (fd < 0) {
        log_str("N31BlueTool: open /dev/cu.bluetooth failed\n");
        if (bt_wake_fd >= 0) sys_close(bt_wake_fd);
        if (gLogFd >= 0) sys_close(gLogFd);
        sys_exit(1);
    }
    drain_rx(fd);

    static const uint8_t kReset[4] = { 0x01, 0x03, 0x0c, 0x00 };
    static const uint8_t kVer[4]   = { 0x01, 0x01, 0x10, 0x00 };
    static const uint8_t kDlMini[4]= { 0x01, 0x2e, 0xfc, 0x00 };
    /* Write_BD_ADDR: 00:1e:c2:31:07:01 in little-endian */
    static const uint8_t kBdAddr[10] = { 0x01, 0x01, 0xfc, 0x06, 0x01, 0x07, 0x31, 0xc2, 0x1e, 0x00 };
    /* Broadcom HCI_VS_Update_UART_Baud_Rate (0xFC18): 1,500,000 (0x0016e360) */
    static const uint8_t kSetBaud[10] = {
        0x01, 0x18, 0xfc, 0x06, 0x00, 0x00,
        (uint8_t)(N31_BT_HI_BAUD & 0xffu),
        (uint8_t)((N31_BT_HI_BAUD >> 8) & 0xffu),
        (uint8_t)((N31_BT_HI_BAUD >> 16) & 0xffu),
        (uint8_t)((N31_BT_HI_BAUD >> 24) & 0xffu)
    };

    /* Always probe live chip state (never rely on a stale .n31_bt_patched marker
     * since /dev/btreset hard-resets BCM2076B1 back to ROM 115200 baud!). */
    uint32_t cur_baud = 115200u;
    (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
    msleep(10);
    drain_rx(fd);

    uint8_t rsp[32];
    int st = hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 250);
    if (st != 0) {
        /* Fallback: chip may already be running at high baud */
        cur_baud = N31_BT_HI_BAUD;
        (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
        msleep(10);
        drain_rx(fd);
        st = hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 250);
    }
    if (st != 0) {
        /* Chip wedged (e.g. interrupted mid-HCD): pulse /dev/btreset to restore clean ROM at 115200 */
        int rfd = sys_open("/dev/btreset", O_RDWR, 0);
        if (rfd >= 0) { msleep(40); sys_close(rfd); msleep(80); }
        cur_baud = 115200u;
        (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
        drain_rx(fd);
        st = hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 400);
    }
    log_str("N31BlueTool: HCI_Reset st="); log_hex((uint32_t)st, 2);
    log_str(" baud="); log_dec(cur_baud); log_str("\n");

    int vst = hci_cmd(fd, kVer, 4, rsp, sizeof(rsp), 1000);
    uint16_t lmp_sub = (vst == 0) ? (uint16_t)(rsp[10] | ((uint16_t)rsp[11] << 8)) : 0;
    log_str("N31BlueTool: initial lmp_sub=0x"); log_hex(lmp_sub, 4); log_str("\n");

    int already_patched = (cur_baud == N31_BT_HI_BAUD);
    if (!already_patched && lmp_sub == 0x4204u) {
        int hfd = sys_open("/usr/share/firmware/bluetooth/bcm2076b1_patchram.hcd", O_RDONLY, 0);
        if (hfd >= 0) {
            uint32_t total = 0;
            while (total < sizeof(gHcdBuf)) {
                int32_t r = sys_read(hfd, gHcdBuf + total, sizeof(gHcdBuf) - total);
                if (r <= 0) break;
                total += (uint32_t)r;
            }
            sys_close(hfd);
            log_str("N31BlueTool: read HCD bytes="); log_dec(total); log_str("\n");

            /* Boost ROM UART to 750,000 baud BEFORE PatchRAM upload so 31 KiB uploads in <1s
             * (well under iOS 3 BTServer's strict 10-second BlueTool watchdog!). */
            if (cur_baud != N31_BT_HI_BAUD) {
                int pre_ust = hci_cmd(fd, kSetBaud, sizeof(kSetBaud), rsp, sizeof(rsp), 1000);
                if (pre_ust == 0) {
                    msleep(20);
                    cur_baud = N31_BT_HI_BAUD;
                    (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
                    msleep(20);
                    drain_rx(fd);
                }
            }

            int dst = hci_cmd(fd, kDlMini, 4, rsp, sizeof(rsp), 1000);
            log_str("N31BlueTool: HCD download start st="); log_hex((uint32_t)dst, 2); log_str("\n");
            msleep(50);

            if (dst == 0) {
                uint32_t pos = 0, recs = 0;
                uint8_t pkt[264];
                while (pos + 3u <= total) {
                    uint8_t plen = gHcdBuf[pos + 2u];
                    if (pos + 3u + plen > total) break;
                    pkt[0] = 0x01u;
                    for (uint32_t i = 0; i < 3u + plen; i++) pkt[1u + i] = gHcdBuf[pos + i];
                    int rst = hci_cmd(fd, pkt, 4u + plen, rsp, sizeof(rsp), 1000);
                    if (rst != 0) {
                        log_str("N31BlueTool: HCD rec "); log_dec(recs);
                        log_str(" err="); log_hex((uint32_t)rst, 2); log_str("\n");
                        break;
                    }
                    recs++;
                    pos += 3u + plen;
                }
                log_str("N31BlueTool: uploaded HCD recs="); log_dec(recs); log_str("\n");
                msleep(250);
                cur_baud = 115200u;
                (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
                drain_rx(fd);
                st = hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 1500);
                vst = hci_cmd(fd, kVer, 4, rsp, sizeof(rsp), 1000);
                lmp_sub = (vst == 0) ? (uint16_t)(rsp[10] | ((uint16_t)rsp[11] << 8)) : 0;
                log_str("N31BlueTool: post-patch Reset st="); log_hex((uint32_t)st, 2);
                log_str(" lmp_sub=0x"); log_hex(lmp_sub, 4); log_str("\n");
                if (pos == total && recs > 0u) {
                    int wfd = sys_open("/var/tmp/.n31_bt_patched", O_WRONLY | O_CREAT | O_TRUNC, 0666);
                    if (wfd >= 0) { (void)sys_write(wfd, "1\n", 2); sys_close(wfd); }
                }
            }
        } else {
            log_str("N31BlueTool: HCD file missing\n");
        }
    }

    int bst = hci_cmd(fd, kBdAddr, sizeof(kBdAddr), rsp, sizeof(rsp), 1000);
    log_str("N31BlueTool: Write_BD_ADDR st="); log_hex((uint32_t)bst, 2); log_str("\n");

    /* Switch BCM2076B1 + S5L8740 UART1 to 1,500,000 baud for full-bitrate A2DP audio */
    if (cur_baud != N31_BT_HI_BAUD) {
        int ust = hci_cmd(fd, kSetBaud, sizeof(kSetBaud), rsp, sizeof(rsp), 1000);
        log_str("N31BlueTool: Update_UART_Baud(750000) st="); log_hex((uint32_t)ust, 2); log_str("\n");
        if (ust == 0) {
            msleep(20);
            uint32_t hi = N31_BT_HI_BAUD;
            (void)sys_ioctl(fd, IOSSIOSPEED, &hi);
            msleep(20);
            drain_rx(fd);
            int hvst = hci_cmd(fd, kVer, 4, rsp, sizeof(rsp), 1000);
            log_str("N31BlueTool: post-baud ReadVer st="); log_hex((uint32_t)hvst, 2); log_str("\n");
        }
    }

    sys_close(fd);
    if (bt_wake_fd >= 0) sys_close(bt_wake_fd);
    if (gLogFd >= 0) sys_close(gLogFd);
    sys_exit(0);
}
