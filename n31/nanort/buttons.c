/* nanort buttons: Home, Power (sleep) and Play/Pause come from the PMU on
 * I2C1 (slave 0x73, reg 7 bit 4 Home, bit 5 Power, reg 8 bit 1 Play), the
 * volume buttons are active-low GPIOs (0x3cf000a4 bit 0 Vol+, bit 1 Vol-).
 * The I2C1 sequence is the one iOS uses on real hardware
 * (xnu/.../AppleARMPlatform/N31PMU.cpp), polled, with the same timeouts.
 * As in iOS, the first reading is taken as "nothing pressed". */
#include "nanort.h"

#define REG32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define I2C1     0x3c900000u
#define CLKCON   0x3c500000u
#define GPIO     0x3cf00000u
#define PMU_ADDR 0x73u
#define BYTE_DONE 0x100u
#define STOP_DONE 0x2000u

static inline uint32_t r32(uint32_t off) { __asm__ volatile("dsb sy" ::: "memory"); uint32_t v = REG32(I2C1 + off); __asm__ volatile("dsb sy" ::: "memory"); return v; }
static inline void w32(uint32_t off, uint32_t v) { REG32(I2C1 + off) = v; __asm__ volatile("dsb sy" ::: "memory"); }

static uint32_t s_stops_lost;

static void i2c1_init(void)
{
    REG32(CLKCON + 0x4c) &= ~0x40u;
    REG32(CLKCON + 0x6c) &= ~0x1000u;
    w32(0x08, 0x40); w32(0x14, 1); w32(0x18, 0); w32(0x04, 0x80); w32(0x00, 0);
    w32(0x04, 0); w32(0x0c, 0x40); w32(0x00, 0x181); w32(0x04, 0x10); w32(0x28, 0);
    w32(0x20, BYTE_DONE | STOP_DONE);
}

static int byte_done(void)
{
    uint64_t t0 = nr_time_us();
    for (uint32_t i = 0; i < 65536u; i++) {
        if ((r32(0x20) & BYTE_DONE) || !(r32(0x04) & 0x20)) return 1;
        if (nr_time_us() - t0 >= 5000u) break;
    }
    return 0;
}

static void resume_ack(uint32_t ack)
{
    w32(0x00, (r32(0x00) & ~0x90u) | ack);
    w32(0x20, BYTE_DONE);
    w32(0x00, r32(0x00));
}

static int i2c_stop(uint32_t mode)
{
    uint32_t tries = (s_stops_lost >= 4u) ? 1u : 10u;
    int done = 0;
    w32(0x20, STOP_DONE);
    w32(0x00, r32(0x00) | 0x2000u);
    while (tries-- && !done) {
        w32(0x04, mode);
        resume_ack(0x80);
        uint64_t t0 = nr_time_us();
        for (uint32_t i = 0; i < 8192u; i++) {
            if ((r32(0x20) & STOP_DONE) || !(r32(0x04) & 0x20)) { done = 1; break; }
            if (nr_time_us() - t0 >= 1000u) break;
        }
    }
    if (!done) { s_stops_lost++; i2c1_init(); return 0; }
    s_stops_lost = 0;
    w32(0x00, r32(0x00) & ~0x2010u);
    w32(0x20, BYTE_DONE | STOP_DONE);
    w32(0x00, r32(0x00));
    return 1;
}

static int i2c_start(uint32_t mode, uint8_t addr8)
{
    nr_delay_us(30);
    uint64_t t0 = nr_time_us();
    while ((r32(0x04) & 0x20) && nr_time_us() - t0 < 1000u) { }
    w32(0x20, BYTE_DONE | STOP_DONE);
    w32(0x00, 0x181);
    w32(0x04, mode);
    w32(0x0c, addr8);
    w32(0x04, mode | 0x20);
    if (!byte_done()) return 0;
    return (r32(0x04) & 1u) == 0;
}

/* Read len registers starting at reg. Returns 1 on success. */
int nr_pmu_read(uint8_t reg, uint8_t *out, uint32_t len)
{
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!i2c_start(0xd0, PMU_ADDR << 1)) { i2c_stop(0xd0); continue; }
        w32(0x0c, reg);
        resume_ack(0x80);
        if (!byte_done() || (r32(0x04) & 1u)) { i2c_stop(0xd0); continue; }
        i2c_stop(0xd0);
        if (!i2c_start(0x90, (PMU_ADDR << 1) | 1)) { i2c_stop(0x90); continue; }
        int ok = 1;
        for (uint32_t i = 0; i < len; i++) {
            resume_ack((i + 1 < len) ? 0x80 : 0x00);
            if (!byte_done()) { ok = 0; break; }
            out[i] = (uint8_t)(r32(0x0c) & 0xff);
        }
        i2c_stop(0x90);
        if (ok) return 1;
    }
    return 0;
}

int nr_pmu_write(uint8_t reg, uint8_t val)
{
    if (!i2c_start(0xd0, PMU_ADDR << 1)) { i2c_stop(0xd0); return 0; }
    w32(0x0c, reg);
    resume_ack(0x80);
    if (!byte_done() || (r32(0x04) & 1u)) { i2c_stop(0xd0); return 0; }
    w32(0x0c, val);
    resume_ack(0x80);
    int ok = byte_done() && !(r32(0x04) & 1u);
    i2c_stop(0xd0);
    return ok;
}

static int s_ready;
static uint8_t s_r7_idle = 0x30, s_r8_idle = 0x02;
static uint32_t s_pmu_btns, s_pending, s_pending_cnt;
static uint64_t s_last_poll;

/* Released levels are 1 (reg 7 bits 4-5, reg 8 bit 1). The idle reading
 * has to repeat and show those bits set; otherwise iOS's defaults are used,
 * so one bad I2C read at start cannot leave a button stuck "pressed". */
int nr_buttons_init(void)
{
    i2c1_init();
    uint8_t r[2], prev[2] = { 0xff, 0xff };
    int good = 0;
    for (int i = 0; i < 6 && !good; i++) {
        if (!nr_pmu_read(7, r, 2)) continue;
        if (r[0] == prev[0] && r[1] == prev[1] && (r[0] & 0x30u) == 0x30u && (r[1] & 0x02u) == 0x02u)
            good = 1;
        prev[0] = r[0]; prev[1] = r[1];
        nr_delay_us(2000);
    }
    if (good) { s_r7_idle = r[0]; s_r8_idle = r[1]; }
    s_ready = 1;
    nr_printf("[nanort] buttons idle r7=%x r8=%x%s\n", s_r7_idle, s_r8_idle, good ? "" : " (defaults)");
    return good ? 0 : -1;
}

/* Current buttons (NR_BTN_* mask). The PMU is read at most every 20 ms and a
 * change has to be seen twice in a row, like iOS does. */
uint32_t nr_buttons(void)
{
    uint32_t cur = 0;
    uint32_t v = REG32(GPIO + 0xa4);
    if (!(v & 1u)) cur |= NR_BTN_VOLUP;
    if (!(v & 2u)) cur |= NR_BTN_VOLDOWN;
    if (s_ready && nr_time_us() - s_last_poll >= 20000u) {
        s_last_poll = nr_time_us();
        uint8_t r[2];
        if (nr_pmu_read(7, r, 2)) {
            uint32_t next = 0;
            if ((r[0] ^ s_r7_idle) & 0x10u) next |= NR_BTN_HOME;
            if ((r[0] ^ s_r7_idle) & 0x20u) next |= NR_BTN_POWER;
            if ((r[1] ^ s_r8_idle) & 0x02u) next |= NR_BTN_PLAY;
            if (next == s_pending) s_pending_cnt++;
            else { s_pending = next; s_pending_cnt = 1; }
            if (s_pending_cnt >= 2u && next != s_pmu_btns) {
                /* acknowledge the PMU's button event bits (read, write back),
                 * as iOS does, so its event line goes idle again */
                uint8_t ev3;
                if (nr_pmu_read(3, &ev3, 1) && ev3) (void)nr_pmu_write(3, ev3);
                s_pmu_btns = next;
            }
        }
    }
    return cur | s_pmu_btns;
}
