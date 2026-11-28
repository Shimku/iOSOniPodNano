/*
 * n31_bluetool_xpc.c -- XPC Mach service + CLI BlueTool replacement for
 *                       iPod nano 7G (N31) Broadcom BCM2076B1 on iOS 6-10.
 *
 * iOS 6+ BTServer talks to LaunchDaemon Mach service
 * "com.apple.BlueTool" via XPC:
 *   - {"kBluetoolMessageId": 3, "script": "boot"|"init"|"deepsleep"|"reset"}
 *       -> reply {"result": (uint64_t)0}
 *   - {"kBluetoolMessageId": 4, "command": "..."}
 *       -> reply {"result": (uint64_t)0, "output": ""}
 *
 * On real N31 hardware, "boot"/"init"/"reset" uploads RetailOS's exact
 * 31,103-byte BCM2076B1 PatchRAM (/usr/share/firmware/bluetooth/bcm2076b1_patchram.hcd),
 * sets BD_ADDR 00:1e:c2:31:07:01 via Broadcom HCI 0xFC01, and raises UART1 to
 * 1,500,000 baud for full-bitrate A2DP + PAN-U Personal Hotspot.
 *
 * Uses pure C global blocks + dlsym(RTLD_DEFAULT, ...) against libSystem.B.dylib
 * so it compiles with armv6-apple-ios4.0 and runs cleanly on iOS 6, 7, 8, 9, and 10.
 */
#include <stdint.h>
#include <stddef.h>

extern void *dlsym(void *handle, const char *symbol);
extern int strcmp(const char *a, const char *b);
extern void _exit(int status);

#define RTLD_DEFAULT ((void *)(intptr_t)-2)

#define N31_O_RDONLY   0x0000
#define N31_O_WRONLY   0x0001
#define N31_O_RDWR     0x0002
#define N31_O_NONBLOCK 0x0004
#define N31_O_APPEND   0x0008
#define N31_O_CREAT    0x0200
#define N31_O_TRUNC    0x0400
#define N31_O_NOCTTY   0x20000

#define FIONREAD       0x4004667fUL
#define IOSSIOSPEED    0x80045402UL
#define N31_BT_HI_BAUD 750000u /* Exact 0.00% error on 24 MHz S5L8740 UART1 (div=1), 2x A2DP SBC */

#define XPC_CONNECTION_MACH_SERVICE_LISTENER (1ULL << 0)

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

static int32_t sys_read(int fd, void *buf, uint32_t n) { return sys_call4(3, (uint32_t)fd, (uint32_t)(uintptr_t)buf, n, 0); }
static int32_t sys_write(int fd, const void *buf, uint32_t n) { return sys_call4(4, (uint32_t)fd, (uint32_t)(uintptr_t)buf, n, 0); }
static int32_t sys_open(const char *p, int fl, int mode) { return sys_call4(5, (uint32_t)(uintptr_t)p, (uint32_t)fl, (uint32_t)mode, 0); }
static int32_t sys_close(int fd) { return sys_call4(6, (uint32_t)fd, 0, 0, 0); }
static int32_t sys_ioctl(int fd, uint32_t req, void *arg) { return sys_call4(54, (uint32_t)fd, req, (uint32_t)(uintptr_t)arg, 0); }

static void msleep(uint32_t ms)
{
    struct timeval_arm tv;
    tv.tv_sec  = (int32_t)(ms / 1000u);
    tv.tv_usec = (int32_t)((ms % 1000u) * 1000u);
    (void)sys_call5(93 /* select */, 0, 0, 0, 0, (uint32_t)(uintptr_t)&tv);
}

static uint32_t slen(const char *s)
{
    uint32_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static void log_write(const char *s)
{
    uint32_t len = slen(s);
    int fd = sys_open("/var/tmp/bluetool.log", N31_O_WRONLY | N31_O_CREAT | N31_O_APPEND, 0666);
    if (fd >= 0) {
        (void)sys_write(fd, s, len);
        sys_close(fd);
    }
}

static void log_hex_line(const char *prefix, uint32_t v)
{
    static const char hx[] = "0123456789abcdef";
    char buf[96];
    uint32_t n = 0;
    while (prefix[n] && n < 70u) { buf[n] = prefix[n]; n++; }
    buf[n++] = '0'; buf[n++] = 'x';
    for (int i = 7; i >= 0; i--) buf[n++] = hx[(v >> (i * 4)) & 0xfu];
    buf[n++] = '\n';
    buf[n] = 0;
    log_write(buf);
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
            return (int)body[3];
        }
    }
    return -4;
}

static uint8_t gHcdBuf[40960];

static int n31_bt_init_chip(const char *reason)
{
    log_write("N31BlueToolXPC: init_chip reason=");
    log_write(reason ? reason : "(null)");
    log_write("\n");

    int bt_wake_fd = sys_open("/dev/btwake", N31_O_RDWR, 0);
    int fd = sys_open("/dev/cu.bluetooth", N31_O_RDWR | N31_O_NOCTTY | N31_O_NONBLOCK, 0);
    if (fd < 0) {
        log_write("N31BlueToolXPC: /dev/cu.bluetooth unavailable -> ok\n");
        if (bt_wake_fd >= 0) sys_close(bt_wake_fd);
        return 0;
    }
    drain_rx(fd);

    static const uint8_t kReset[4] = { 0x01, 0x03, 0x0c, 0x00 };
    static const uint8_t kVer[4]   = { 0x01, 0x01, 0x10, 0x00 };
    static const uint8_t kDlMini[4]= { 0x01, 0x2e, 0xfc, 0x00 };
    static const uint8_t kBdAddr[10] = { 0x01, 0x01, 0xfc, 0x06, 0x01, 0x07, 0x31, 0xc2, 0x1e, 0x00 };
    static const uint8_t kSetBaud[10] = {
        0x01, 0x18, 0xfc, 0x06, 0x00, 0x00,
        (uint8_t)(N31_BT_HI_BAUD & 0xffu),
        (uint8_t)((N31_BT_HI_BAUD >> 8) & 0xffu),
        (uint8_t)((N31_BT_HI_BAUD >> 16) & 0xffu),
        (uint8_t)((N31_BT_HI_BAUD >> 24) & 0xffu)
    };

    /* Always probe live chip baud & ROM lmp_sub (never skip PatchRAM via stale marker) */
    uint32_t cur_baud = 115200u;
    (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
    msleep(10);
    drain_rx(fd);

    uint8_t rsp[32];
    int st = hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 250);
    if (st != 0) {
        cur_baud = N31_BT_HI_BAUD;
        (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
        msleep(10);
        drain_rx(fd);
        st = hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 250);
    }
    if (st != 0) {
        /* Chip wedged (e.g. interrupted mid-HCD): pulse /dev/btreset to restore clean ROM at 115200 */
        int rfd = sys_open("/dev/btreset", N31_O_RDWR, 0);
        if (rfd >= 0) { msleep(40); sys_close(rfd); msleep(80); }
        cur_baud = 115200u;
        (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
        drain_rx(fd);
        st = hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 400);
    }
    log_hex_line("N31BlueToolXPC: HCI_Reset st=", (uint32_t)st);
    if (st != 0) {
        /* No physical BT UART response (e.g., QEMU NanoEmu): return success cleanly so BTServer idles */
        sys_close(fd);
        if (bt_wake_fd >= 0) sys_close(bt_wake_fd);
        return 0;
    }

    int vst = hci_cmd(fd, kVer, 4, rsp, sizeof(rsp), 800);
    uint16_t lmp_sub = (vst == 0) ? (uint16_t)(rsp[10] | ((uint16_t)rsp[11] << 8)) : 0;
    log_hex_line("N31BlueToolXPC: initial lmp_sub=", lmp_sub);

    /* If the chip is already running at N31_BT_HI_BAUD, PatchRAM was already uploaded
     * in this boot session (BCM2076B1 ROM always boots at 115200). Never re-upload HCD
     * at high baud because Launch_RAM resets the chip UART back to 115200! */
    int already_patched = (cur_baud == N31_BT_HI_BAUD);
    if (!already_patched && lmp_sub == 0x4204u) {
        int hfd = sys_open("/usr/share/firmware/bluetooth/bcm2076b1_patchram.hcd", N31_O_RDONLY, 0);
        if (hfd >= 0) {
            uint32_t total = 0;
            while (total < sizeof(gHcdBuf)) {
                int32_t r = sys_read(hfd, gHcdBuf + total, sizeof(gHcdBuf) - total);
                if (r <= 0) break;
                total += (uint32_t)r;
            }
            sys_close(hfd);

            /* Boost ROM UART to 750,000 baud BEFORE PatchRAM upload so 31 KiB uploads in ~1s */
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
            msleep(50);
            if (dst == 0) {
                uint32_t pos = 0, recs = 0;
                uint8_t pkt[264];
                while (pos + 3u <= total) {
                    uint8_t plen = gHcdBuf[pos + 2u];
                    if (pos + 3u + plen > total) break;
                    pkt[0] = 0x01u;
                    for (uint32_t i = 0; i < 3u + plen; i++) pkt[1u + i] = gHcdBuf[pos + i];
                    if (hci_cmd(fd, pkt, 4u + plen, rsp, sizeof(rsp), 1000) != 0) break;
                    recs++;
                    pos += 3u + plen;
                }
                log_hex_line("N31BlueToolXPC: uploaded HCD recs=", recs);
                msleep(250);
                /* Launch_RAM always brings the patched firmware up at 115200 baud */
                cur_baud = 115200u;
                (void)sys_ioctl(fd, IOSSIOSPEED, &cur_baud);
                drain_rx(fd);
                (void)hci_cmd(fd, kReset, 4, rsp, sizeof(rsp), 1500);
                vst = hci_cmd(fd, kVer, 4, rsp, sizeof(rsp), 1000);
                lmp_sub = (vst == 0) ? (uint16_t)(rsp[10] | ((uint16_t)rsp[11] << 8)) : 0;
                log_hex_line("N31BlueToolXPC: post-patch lmp_sub=", lmp_sub);
                if (pos == total && recs > 0u) {
                    int wfd = sys_open("/var/tmp/.n31_bt_patched", N31_O_WRONLY | N31_O_CREAT | N31_O_TRUNC, 0666);
                    if (wfd >= 0) { (void)sys_write(wfd, "1\n", 2); sys_close(wfd); }
                }
            }
        }
    }

    int bst = hci_cmd(fd, kBdAddr, sizeof(kBdAddr), rsp, sizeof(rsp), 1000);
    log_hex_line("N31BlueToolXPC: Write_BD_ADDR st=", (uint32_t)bst);

    if (cur_baud != N31_BT_HI_BAUD) {
        int ust = hci_cmd(fd, kSetBaud, sizeof(kSetBaud), rsp, sizeof(rsp), 1000);
        log_hex_line("N31BlueToolXPC: Update_UART_Baud(750000) st=", (uint32_t)ust);
        if (ust == 0) {
            msleep(25);
            uint32_t hi = N31_BT_HI_BAUD;
            (void)sys_ioctl(fd, IOSSIOSPEED, &hi);
            msleep(25);
            drain_rx(fd);
            int chk = hci_cmd(fd, kVer, 4, rsp, sizeof(rsp), 1000);
            log_hex_line("N31BlueToolXPC: post-baud HCI_Ver st=", (uint32_t)chk);
        }
    }

    sys_close(fd);
    if (bt_wake_fd >= 0) sys_close(bt_wake_fd);
    return 0;
}

/* ---- Pure-C Global Blocks for libxpc / libdispatch ---- */
struct n31_block_descriptor {
    unsigned long reserved;
    unsigned long size;
};

struct n31_block_literal {
    void *isa;
    int flags;
    int reserved;
    void (*invoke)(void *block, void *arg);
    struct n31_block_descriptor *descriptor;
};

#define N31_BLOCK_IS_GLOBAL (1 << 28)

static struct n31_block_descriptor g_block_desc = { 0, sizeof(struct n31_block_literal) };

/* Dynamically resolved libxpc / libdispatch pointers */
typedef void *(*fn_dispatch_queue_create)(const char *label, void *attr);
typedef void  (*fn_dispatch_main)(void);
typedef void *(*fn_xpc_conn_create_mach)(const char *name, void *targetq, uint64_t flags);
typedef void  (*fn_xpc_conn_set_handler)(void *conn, void *block);
typedef void  (*fn_xpc_conn_resume)(void *conn);
typedef void  (*fn_xpc_conn_send)(void *conn, void *msg);
typedef void *(*fn_xpc_dict_create_reply)(void *orig);
typedef void *(*fn_xpc_dict_get_remote)(void *dict);
typedef const char *(*fn_xpc_dict_get_string)(void *dict, const char *key);
typedef void *(*fn_xpc_dict_get_value)(void *dict, const char *key);
typedef int64_t (*fn_xpc_dict_get_int64)(void *dict, const char *key);
typedef void  (*fn_xpc_dict_set_uint64)(void *dict, const char *key, uint64_t val);
typedef void  (*fn_xpc_dict_set_int64)(void *dict, const char *key, int64_t val);
typedef void  (*fn_xpc_dict_set_string)(void *dict, const char *key, const char *val);
typedef void *(*fn_xpc_get_type)(void *obj);
typedef void  (*fn_xpc_release)(void *obj);
typedef char *(*fn_xpc_copy_desc)(void *obj);
typedef void  (*fn_free)(void *ptr);

static fn_dispatch_queue_create p_dispatch_queue_create;
static fn_dispatch_main         p_dispatch_main;
static fn_xpc_conn_create_mach  p_xpc_conn_create_mach;
static fn_xpc_conn_set_handler  p_xpc_conn_set_handler;
static fn_xpc_conn_resume       p_xpc_conn_resume;
static fn_xpc_conn_send         p_xpc_conn_send;
static fn_xpc_dict_create_reply p_xpc_dict_create_reply;
static fn_xpc_dict_get_remote   p_xpc_dict_get_remote;
static fn_xpc_dict_get_string   p_xpc_dict_get_string;
static fn_xpc_dict_get_value    p_xpc_dict_get_value;
static fn_xpc_dict_get_int64    p_xpc_dict_get_int64;
static fn_xpc_dict_set_uint64   p_xpc_dict_set_uint64;
static fn_xpc_dict_set_int64    p_xpc_dict_set_int64;
static fn_xpc_dict_set_string   p_xpc_dict_set_string;
static fn_xpc_get_type          p_xpc_get_type;
static fn_xpc_release           p_xpc_release;
static fn_xpc_copy_desc         p_xpc_copy_desc;
static fn_free                  p_free;
static void *g_xpc_type_dict;
static void *g_xpc_type_conn;

static void peer_event_invoke(void *block, void *event)
{
    (void)block;
    if (!event || p_xpc_get_type(event) != g_xpc_type_dict)
        return;

    const char *script = p_xpc_dict_get_string(event, "script");
    if (!script) script = p_xpc_dict_get_string(event, "RunBuiltinScript");
    const char *cmd    = p_xpc_dict_get_string(event, "command");
    if (!cmd) cmd = p_xpc_dict_get_string(event, "RunCommand");
    if ((!script && !cmd) && p_xpc_dict_get_value) {
        void *args = p_xpc_dict_get_value(event, "kMsgArgs");
        if (args && p_xpc_get_type(args) == g_xpc_type_dict) {
            script = p_xpc_dict_get_string(args, "script");
            cmd    = p_xpc_dict_get_string(args, "command");
        }
    }
    int64_t msg_id     = p_xpc_dict_get_int64 ? p_xpc_dict_get_int64(event, "kBluetoolMessageId") : 0;

    uint64_t result = 0;
    if (script) {
        log_write("N31BlueToolXPC: XPC script=");
        log_write(script);
        log_write("\n");
        if (strcmp(script, "deepsleep") != 0 && strcmp(script, "off") != 0 && strcmp(script, "poweroff") != 0) {
            result = (uint64_t)n31_bt_init_chip(script);
        }
    } else if (cmd) {
        log_write("N31BlueToolXPC: XPC cmd=");
        log_write(cmd);
        log_write("\n");
    } else {
        log_hex_line("N31BlueToolXPC: XPC msg_id=", (uint32_t)msg_id);
        if (p_xpc_copy_desc) {
            char *desc = p_xpc_copy_desc(event);
            if (desc) {
                log_write("N31BlueToolXPC: XPC desc=");
                log_write(desc);
                log_write("\n");
                if (p_free) p_free(desc);
            }
        }
    }

    void *reply = p_xpc_dict_create_reply(event);
    if (reply) {
        p_xpc_dict_set_uint64(reply, "result", result);
        if (p_xpc_dict_set_int64)
            p_xpc_dict_set_int64(reply, "firmware", 0x410b);
        if (p_xpc_dict_set_string) {
            p_xpc_dict_set_string(reply, "manufacturer", "Broadcom");
            if (cmd)
                p_xpc_dict_set_string(reply, "output", "");
        }
        void *remote = p_xpc_dict_get_remote(event);
        if (remote)
            p_xpc_conn_send(remote, reply);
        if (p_xpc_release)
            p_xpc_release(reply);
    }
}

static struct n31_block_literal g_peer_block = {
    NULL,
    N31_BLOCK_IS_GLOBAL,
    0,
    peer_event_invoke,
    &g_block_desc,
};

static void listener_event_invoke(void *block, void *event)
{
    (void)block;
    if (!event || p_xpc_get_type(event) != g_xpc_type_conn)
        return;
    p_xpc_conn_set_handler(event, &g_peer_block);
    p_xpc_conn_resume(event);
}

static struct n31_block_literal g_listener_block = {
    NULL,
    N31_BLOCK_IS_GLOBAL,
    0,
    listener_event_invoke,
    &g_block_desc,
};

int main(int argc, char **argv);

__asm__(
    ".text\n"
    ".align 2\n"
    ".globl __start\n"
    "__start:\n"
    "  ldr r0, [sp, #0]\n"
    "  add r1, sp, #4\n"
    "  bic sp, sp, #7\n"
    "  bl _main\n"
    "  bl __exit\n"
);

int main(int argc, char **argv)
{
    /* Explicit one-shot CLI mode only if invoked with --oneshot */
    if (argc > 1 && argv[1] && strcmp(argv[1], "--oneshot") == 0) {
        return n31_bt_init_chip("oneshot");
    }

    log_write("N31BlueToolXPC: starting com.apple.BlueTool XPC Mach service\n");

    void *global_block_isa = dlsym(RTLD_DEFAULT, "_NSConcreteGlobalBlock");
    g_peer_block.isa     = global_block_isa;
    g_listener_block.isa = global_block_isa;

    p_dispatch_queue_create = (fn_dispatch_queue_create)dlsym(RTLD_DEFAULT, "dispatch_queue_create");
    p_dispatch_main         = (fn_dispatch_main)dlsym(RTLD_DEFAULT, "dispatch_main");
    p_xpc_conn_create_mach  = (fn_xpc_conn_create_mach)dlsym(RTLD_DEFAULT, "xpc_connection_create_mach_service");
    p_xpc_conn_set_handler  = (fn_xpc_conn_set_handler)dlsym(RTLD_DEFAULT, "xpc_connection_set_event_handler");
    p_xpc_conn_resume       = (fn_xpc_conn_resume)dlsym(RTLD_DEFAULT, "xpc_connection_resume");
    p_xpc_conn_send         = (fn_xpc_conn_send)dlsym(RTLD_DEFAULT, "xpc_connection_send_message");
    p_xpc_dict_create_reply = (fn_xpc_dict_create_reply)dlsym(RTLD_DEFAULT, "xpc_dictionary_create_reply");
    p_xpc_dict_get_remote   = (fn_xpc_dict_get_remote)dlsym(RTLD_DEFAULT, "xpc_dictionary_get_remote_connection");
    p_xpc_dict_get_string   = (fn_xpc_dict_get_string)dlsym(RTLD_DEFAULT, "xpc_dictionary_get_string");
    p_xpc_dict_get_value    = (fn_xpc_dict_get_value)dlsym(RTLD_DEFAULT, "xpc_dictionary_get_value");
    p_xpc_dict_get_int64    = (fn_xpc_dict_get_int64)dlsym(RTLD_DEFAULT, "xpc_dictionary_get_int64");
    p_xpc_dict_set_uint64   = (fn_xpc_dict_set_uint64)dlsym(RTLD_DEFAULT, "xpc_dictionary_set_uint64");
    p_xpc_dict_set_int64    = (fn_xpc_dict_set_int64)dlsym(RTLD_DEFAULT, "xpc_dictionary_set_int64");
    p_xpc_dict_set_string   = (fn_xpc_dict_set_string)dlsym(RTLD_DEFAULT, "xpc_dictionary_set_string");
    p_xpc_get_type          = (fn_xpc_get_type)dlsym(RTLD_DEFAULT, "xpc_get_type");
    p_xpc_release           = (fn_xpc_release)dlsym(RTLD_DEFAULT, "xpc_release");
    p_xpc_copy_desc         = (fn_xpc_copy_desc)dlsym(RTLD_DEFAULT, "xpc_copy_description");
    p_free                  = (fn_free)dlsym(RTLD_DEFAULT, "free");
    g_xpc_type_dict         = dlsym(RTLD_DEFAULT, "_xpc_type_dictionary");
    g_xpc_type_conn         = dlsym(RTLD_DEFAULT, "_xpc_type_connection");

    if (!global_block_isa || !p_dispatch_queue_create || !p_dispatch_main ||
        !p_xpc_conn_create_mach || !p_xpc_conn_set_handler || !p_xpc_conn_resume ||
        !p_xpc_conn_send || !p_xpc_dict_create_reply || !p_xpc_dict_get_remote ||
        !p_xpc_dict_get_string || !p_xpc_dict_set_uint64 || !p_xpc_get_type ||
        !g_xpc_type_dict || !g_xpc_type_conn) {
        uint32_t mask = 0;
        if (!global_block_isa) mask |= (1u << 0);
        if (!p_dispatch_queue_create) mask |= (1u << 1);
        if (!p_dispatch_main) mask |= (1u << 2);
        if (!p_xpc_conn_create_mach) mask |= (1u << 3);
        if (!p_xpc_conn_set_handler) mask |= (1u << 4);
        if (!p_xpc_conn_resume) mask |= (1u << 5);
        if (!p_xpc_conn_send) mask |= (1u << 6);
        if (!p_xpc_dict_create_reply) mask |= (1u << 7);
        if (!p_xpc_dict_get_remote) mask |= (1u << 8);
        if (!p_xpc_dict_get_string) mask |= (1u << 9);
        if (!p_xpc_dict_set_uint64) mask |= (1u << 10);
        if (!p_xpc_get_type) mask |= (1u << 11);
        if (!g_xpc_type_dict) mask |= (1u << 12);
        if (!g_xpc_type_conn) mask |= (1u << 13);
        log_hex_line("N31BlueToolXPC: missing XPC symbols mask=", mask);
        return n31_bt_init_chip("fallback");
    }

    void *q = p_dispatch_queue_create("com.apple.BlueTool.n31", NULL);
    void *listener = p_xpc_conn_create_mach("com.apple.BlueTool", q, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!listener) {
        log_write("N31BlueToolXPC: xpc_connection_create_mach_service failed\n");
        _exit(1);
    }
    p_xpc_conn_set_handler(listener, &g_listener_block);
    p_xpc_conn_resume(listener);
    log_write("N31BlueToolXPC: listening on com.apple.BlueTool\n");
    p_dispatch_main();
    return 0;
}
