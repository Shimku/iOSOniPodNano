/*
 * n31_bt_sk_shim.c -- Lightweight userspace Skywalk os_channel bridge for
 *                     iOS 10 BTServer over N31's "com.apple.uart.bluetooth"
 *                     kernel control socket.
 *
 * iOS 10.3.4 BTServer opens "com.apple.uart.sk.bluetooth" and expects a
 * Skywalk os_channel with a TX ring (dir=0), RX ring (dir=2), and kevent-
 * pollable fd. This shim backs os_channel_* directly on our real kernel
 * control socket "com.apple.uart.bluetooth", giving stock iOS 10 BTServer
 * full native H4 UART I/O and EVFILT_READ/EVFILT_WRITE kevent wakeups on
 * the BCM2076B1 controller.
 */
#include <stdint.h>
#include <stddef.h>

extern void *malloc(size_t sz);
extern void  free(void *p);
extern void *memset(void *s, int c, size_t n);
extern void *memcpy(void *d, const void *s, size_t n);

static inline int32_t sys_call6(int32_t num, uint32_t a0, uint32_t a1, uint32_t a2,
                                uint32_t a3, uint32_t a4, uint32_t a5)
{
    register uint32_t r0 __asm__("r0") = a0;
    register uint32_t r1 __asm__("r1") = a1;
    register uint32_t r2 __asm__("r2") = a2;
    register uint32_t r3 __asm__("r3") = a3;
    register uint32_t r4 __asm__("r4") = a4;
    register uint32_t r5 __asm__("r5") = a5;
    register int32_t  r12 __asm__("r12") = num;
    uint32_t carry = 0;
    __asm__ volatile(
        "svc #0x80\n"
        "movcc %[c], #0\n"
        "movcs %[c], #1\n"
        : "+r"(r0), [c] "=r"(carry)
        : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r12)
        : "memory", "cc"
    );
    return carry ? -(int32_t)r0 : (int32_t)r0;
}

static int sys_socket(int d, int t, int p) { return sys_call6(97, (uint32_t)d, (uint32_t)t, (uint32_t)p, 0, 0, 0); }
static int sys_connect(int s, const void *a, uint32_t l) { return sys_call6(98, (uint32_t)s, (uint32_t)(uintptr_t)a, l, 0, 0, 0); }
static int sys_ioctl(int fd, uint32_t req, void *arg) { return sys_call6(54, (uint32_t)fd, req, (uint32_t)(uintptr_t)arg, 0, 0, 0); }
static int sys_fcntl(int fd, int cmd, int arg) { return sys_call6(92, (uint32_t)fd, (uint32_t)cmd, (uint32_t)arg, 0, 0, 0); }
static int sys_close(int fd) { return sys_call6(6, (uint32_t)fd, 0, 0, 0, 0, 0); }
static int sys_send(int s, const void *b, uint32_t l, int fl) { return sys_call6(133, (uint32_t)s, (uint32_t)(uintptr_t)b, l, (uint32_t)fl, 0, 0); }
static int sys_recv(int s, void *b, uint32_t l, int fl) { return sys_call6(29, (uint32_t)s, (uint32_t)(uintptr_t)b, l, (uint32_t)fl, 0, 0); }

#define PF_SYSTEM         32
#define AF_SYSTEM         32
#define SOCK_STREAM       1
#define SYSPROTO_CONTROL  2
#define AF_SYS_CONTROL    2
#define CTLIOCGINFO       0xc0644e03UL
#define F_GETFL           3
#define F_SETFL           4
#define O_NONBLOCK        0x0004
#define MSG_DONTWAIT      0x80
#define EAGAIN            35

struct n31_ctl_info {
    uint32_t ctl_id;
    char     ctl_name[96];
};

struct n31_sockaddr_ctl {
    uint8_t  sc_len;
    uint8_t  sc_family;
    uint16_t ss_sysaddr;
    uint32_t sc_id;
    uint32_t sc_unit;
    uint32_t sc_reserved[5];
};

/* Matches iOS 10 ARM32 slot_prop_t layout (sp_len at +2, sp_buf_ptr at +16) */
struct n31_slot_prop {
    uint16_t sp_ext_flags;
    uint16_t sp_len;
    uint32_t sp_flags;
    uint64_t sp_pad;
    uint64_t sp_buf_ptr;
};

#define N31_SK_SLOTS   4
#define N31_SK_BUF_SZ  2048

struct n31_sk_chan;

struct n31_sk_ring {
    struct n31_sk_chan *ch;
    int                 is_rx;
    uint32_t            pending_slots;
    uint16_t            tx_lens[N31_SK_SLOTS];
    uint8_t             bufs[N31_SK_SLOTS][N31_SK_BUF_SZ];
};

struct n31_sk_chan {
    int                fd;
    struct n31_sk_ring tx_ring;
    struct n31_sk_ring rx_ring;
};

static int open_uart_kctl(void)
{
    int fd = sys_socket(PF_SYSTEM, SOCK_STREAM, SYSPROTO_CONTROL);
    if (fd < 0)
        return -1;

    struct n31_ctl_info ci;
    memset(&ci, 0, sizeof(ci));
    static const char kName[] = "com.apple.uart.bluetooth";
    memcpy(ci.ctl_name, kName, sizeof(kName));
    if (sys_ioctl(fd, (uint32_t)CTLIOCGINFO, &ci) < 0) {
        sys_close(fd);
        return -1;
    }

    struct n31_sockaddr_ctl sa;
    memset(&sa, 0, sizeof(sa));
    sa.sc_len     = (uint8_t)sizeof(sa);
    sa.sc_family  = AF_SYSTEM;
    sa.ss_sysaddr = AF_SYS_CONTROL;
    sa.sc_id      = ci.ctl_id;
    sa.sc_unit    = 0;
    if (sys_connect(fd, &sa, sizeof(sa)) < 0) {
        sys_close(fd);
        return -1;
    }

    int fl = sys_fcntl(fd, F_GETFL, 0);
    if (fl >= 0)
        (void)sys_fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    return fd;
}

void *os_channel_attr_create(void)
{
    return malloc(64);
}

void os_channel_attr_destroy(void *attr)
{
    if (attr) free(attr);
}

int os_channel_attr_set(void *attr, uint32_t type, uint64_t val)
{
    (void)attr; (void)type; (void)val;
    return 0;
}

int os_channel_attr_get(void *attr, uint32_t type, uint64_t *val)
{
    (void)attr;
    if (val) {
        switch (type) {
        case 0u: case 1u: *val = 1u; break;               /* TX/RX ring count */
        case 2u: case 3u: *val = N31_SK_SLOTS; break;     /* TX/RX slot count */
        case 4u:          *val = N31_SK_BUF_SZ; break;    /* slot buffer size */
        default:          *val = 0u; break;
        }
    }
    return 0;
}

int os_channel_read_attr(void *ch, void *attr)
{
    (void)ch; (void)attr;
    return 0;
}

void *os_channel_create(const void *uuid, uint32_t ring_id)
{
    (void)uuid; (void)ring_id;
    int fd = open_uart_kctl();
    if (fd < 0)
        return NULL;
    struct n31_sk_chan *ch = (struct n31_sk_chan *)malloc(sizeof(*ch));
    if (!ch) {
        sys_close(fd);
        return NULL;
    }
    memset(ch, 0, sizeof(*ch));
    ch->fd            = fd;
    ch->tx_ring.ch    = ch;
    ch->tx_ring.is_rx = 0;
    ch->rx_ring.ch    = ch;
    ch->rx_ring.is_rx = 1;
    return ch;
}

void *os_channel_create_extended(const void *uuid, uint32_t ring_id, uint32_t dir, int32_t ring_set, void *attr)
{
    (void)dir; (void)ring_set; (void)attr;
    return os_channel_create(uuid, ring_id);
}

void os_channel_destroy(void *ch_ptr)
{
    struct n31_sk_chan *ch = (struct n31_sk_chan *)ch_ptr;
    if (!ch) return;
    if (ch->fd >= 0) sys_close(ch->fd);
    free(ch);
}

int os_channel_get_fd(void *ch_ptr)
{
    struct n31_sk_chan *ch = (struct n31_sk_chan *)ch_ptr;
    return ch ? ch->fd : -1;
}

uint32_t os_channel_ring_id(void *ch_ptr, uint32_t dir)
{
    (void)ch_ptr;
    return (dir == 0u) ? 0u : 1u;
}

void *os_channel_tx_ring(void *ch_ptr, uint32_t ring_id)
{
    (void)ring_id;
    struct n31_sk_chan *ch = (struct n31_sk_chan *)ch_ptr;
    return ch ? &ch->tx_ring : NULL;
}

void *os_channel_rx_ring(void *ch_ptr, uint32_t ring_id)
{
    (void)ring_id;
    struct n31_sk_chan *ch = (struct n31_sk_chan *)ch_ptr;
    return ch ? &ch->rx_ring : NULL;
}

uint32_t os_channel_available_slot_count(void *ring_ptr)
{
    struct n31_sk_ring *r = (struct n31_sk_ring *)ring_ptr;
    if (!r) return 0u;
    if (!r->is_rx)
        return (r->pending_slots < N31_SK_SLOTS) ? (N31_SK_SLOTS - r->pending_slots) : 0u;
    return 1u;
}

uintptr_t os_channel_get_next_slot(void *ring_ptr, uintptr_t prev_slot, struct n31_slot_prop *prop)
{
    struct n31_sk_ring *r = (struct n31_sk_ring *)ring_ptr;
    if (!r || !r->ch || r->ch->fd < 0)
        return 0;

    uint32_t idx = (uint32_t)prev_slot; /* slot handles are 1..N31_SK_SLOTS */
    if (idx >= N31_SK_SLOTS)
        return 0;

    if (!r->is_rx) {
        if (prop) {
            memset(prop, 0, sizeof(*prop));
            prop->sp_len     = (uint16_t)N31_SK_BUF_SZ;
            prop->sp_buf_ptr = (uint64_t)(uintptr_t)r->bufs[idx];
        }
        return (uintptr_t)(idx + 1u);
    }

    /* RX ring: non-blocking read from com.apple.uart.bluetooth */
    int n = sys_recv(r->ch->fd, r->bufs[idx], N31_SK_BUF_SZ, MSG_DONTWAIT);
    if (n <= 0)
        return 0;
    if (prop) {
        memset(prop, 0, sizeof(*prop));
        prop->sp_len     = (uint16_t)n;
        prop->sp_buf_ptr = (uint64_t)(uintptr_t)r->bufs[idx];
    }
    return (uintptr_t)(idx + 1u);
}

void os_channel_set_slot_properties(void *ring_ptr, uintptr_t slot, const struct n31_slot_prop *prop)
{
    struct n31_sk_ring *r = (struct n31_sk_ring *)ring_ptr;
    if (!r || r->is_rx || slot == 0 || slot > N31_SK_SLOTS || !prop)
        return;
    uint16_t len = prop->sp_len;
    if (len > N31_SK_BUF_SZ) len = N31_SK_BUF_SZ;
    r->tx_lens[slot - 1u] = len;
}

int os_channel_advance_slot(void *ring_ptr, uintptr_t slot)
{
    struct n31_sk_ring *r = (struct n31_sk_ring *)ring_ptr;
    if (!r || slot == 0 || slot > N31_SK_SLOTS)
        return 0;
    if (!r->is_rx)
        r->pending_slots = (uint32_t)slot;
    return 0;
}

int os_channel_sync(void *ch_ptr, uint32_t dir)
{
    struct n31_sk_chan *ch = (struct n31_sk_chan *)ch_ptr;
    if (!ch || ch->fd < 0)
        return -1;
    if (dir == 0u) {
        uint32_t nslots = ch->tx_ring.pending_slots;
        if (nslots > N31_SK_SLOTS) nslots = N31_SK_SLOTS;
        for (uint32_t i = 0; i < nslots; i++) {
            uint16_t len = ch->tx_ring.tx_lens[i];
            const uint8_t *p = ch->tx_ring.bufs[i];
            uint16_t sent = 0;
            while (sent < len) {
                int w = sys_send(ch->fd, p + sent, (uint32_t)(len - sent), 0);
                if (w > 0) {
                    sent += (uint16_t)w;
                } else if (w == -EAGAIN) {
                    continue;
                } else {
                    ch->tx_ring.pending_slots = 0;
                    return -1;
                }
            }
            ch->tx_ring.tx_lens[i] = 0;
        }
        ch->tx_ring.pending_slots = 0;
    }
    return 0;
}
