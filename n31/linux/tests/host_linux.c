/*
 * Host test of the Linux bundle under iPod-like conditions: the iPod's
 * memory (0x08000000..0x0bffffff) is mapped at the same addresses, and the
 * steps between "the iOS app has the file" and "Linux starts" are run:
 *   1. the app's checks and placement (copies of nanort_stage() steps 3, 4
 *      and 6 in NanoApps apps/ios/ios.c, and nanort_place() in
 *      nanoapp_place.c): XBOT header, regions, place, CRC-32, file table;
 *   2. the xboot stub (n31/xboot/stub.S): copy the regions, clear the page
 *      table area;
 *   3. shim.c's checks (compiled in with SHIM_HOST, registers simulated).
 * Then it compares what Linux would get (zImage, device tree) with the
 * original file.
 *
 * Usage: host_linux BUNDLE APP_LO APP_HI ok|sweep STEP|fuzz SEED N|fuzz-mem SEED N|split
 */
#define _GNU_SOURCE
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define SHIM_HOST
#include "../shim.c"

#define NANORT_LO_PA      0x08000000u
#define NANORT_HI_PA      0x0bd00000u
#define NANORT_NRFS_PA    0x0bd00000u
#define NANORT_NRFS_MAGIC 0x5346524eu
#define XBOT_MAGIC        0x544f4258u

struct xbot_hdr { uint32_t magic, entry_pa, bootargs_pa, top_pa, num_regions; };
struct xbot_region { uint32_t dst_pa, src_off, copy_len, zero_len; };

static int ranges_overlap(uint32_t a, uint32_t alen, uint32_t b, uint32_t blen)
{
    return a < b + blen && b < a + alen;
}
#include "nanoapp_place.c"

/* ---- simulated registers ---- */
static uint32_t g_regs[4096], g_time;
volatile uint32_t *shim_host_reg(uint32_t a)
{
    if (a == 0x3c700084u) { g_time += 700u; g_regs[0] = g_time; return &g_regs[0]; }
    if (a == 0x3d800044u) { g_regs[1] = 0x500000u; return &g_regs[1]; }   /* DSI FIFO ready */
    if (a == 0x3dd00018u || a == 0x38300000u + 0x8c) { g_regs[2] = 0; return &g_regs[2]; }
    return &g_regs[8 + ((a >> 2) & 4087u)];
}
static jmp_buf g_jb;
static uint32_t g_fail_rgb;
void shim_host_fail(uint32_t rgb, const char *why)
{
    (void)why;
    g_fail_rgb = rgb;
    longjmp(g_jb, 1);
}

/* ---- the NanoApp's side ---- */
static uint8_t *g_file;
static uint32_t g_ksize, g_app_lo, g_app_hi;

static uint32_t crc32h(const uint8_t *p, uint32_t n, uint32_t c)
{
    static uint32_t t[256];
    if (!t[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1u) ? 0xedb88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
    c = ~c;
    while (n--) c = t[(c ^ *p++) & 0xffu] ^ (c >> 8);
    return ~c;
}

enum { R_STARTS, R_APP_HEADER, R_APP_FIT, R_APP_CRC, R_SHIM, R_NREASONS };
static const char *const k_reason[] = { "Linux starts", "app: not a bundle (blue)",
    "app: does not fit (orange)", "app: damaged (yellow)", "shim refused" };

/* Steps 3, 4 and 6 of nanort_stage(), on file f; places the bundle. */
static int app_load(const uint8_t *f, uint32_t *stage_out, uint32_t *head_out, uint32_t *rest_out)
{
    uint32_t ksize = g_ksize;
    const struct xbot_hdr *xh = (const void *)(f + 0x400u);
    uint32_t nreg = xh->num_regions;
    if (xh->magic != XBOT_MAGIC || nreg == 0u || nreg > 32u) return R_APP_HEADER;
    const struct xbot_region *rg = (const void *)(f + 0x400u + sizeof *xh);
    uint32_t min_head = 0u;
    for (uint32_t i = 0; i < nreg; i++) {
        uint32_t end = rg[i].dst_pa + rg[i].copy_len + rg[i].zero_len;
        if (((rg[i].dst_pa | rg[i].src_off | rg[i].copy_len | rg[i].zero_len) & 3u) ||
            rg[i].dst_pa < NANORT_LO_PA || end > 0x0c000000u || end < rg[i].dst_pa ||
            rg[i].src_off > ksize || rg[i].copy_len > ksize - rg[i].src_off)
            return R_APP_HEADER;
        if (rg[i].src_off + rg[i].copy_len > min_head) min_head = rg[i].src_off + rg[i].copy_len;
    }
    min_head = (min_head + 0xfffu) & ~0xfffu;
    if (xh->entry_pa < NANORT_LO_PA || xh->entry_pa >= NANORT_HI_PA || (xh->entry_pa & 3u) ||
        xh->top_pa < NANORT_HI_PA || xh->top_pa > 0x0c000000u - 0x4000u || (xh->top_pa & 0x3fffu))
        return R_APP_HEADER;
    uint32_t lo = g_app_lo > 0x200000u ? g_app_lo - 0x200000u : 0u, hi = g_app_hi + 0x200000u;
    uint32_t stage = 0, head = 0, rest = 0;
    if (!nanort_place(ksize, min_head, rg, nreg, xh->top_pa, lo, hi, &stage, &head, &rest))
        return R_APP_FIT;
    /* step 5: "stream from NAND" */
    memcpy((void *)(uintptr_t)stage, f, head);
    if (head < ksize) memcpy((void *)(uintptr_t)rest, f + head, ksize - head);
    /* step 6 */
    const struct xbot_hdr *sh = (const void *)(uintptr_t)(stage + 0x400u);
    const struct xbot_region *sr = (const void *)(uintptr_t)(stage + 0x400u + sizeof *sh);
    if (sh->magic != XBOT_MAGIC || sh->num_regions != nreg) return R_APP_HEADER;
    uint32_t *dir = NULL;
    for (uint32_t i = 0; i < nreg; i++)
        if (sr[i].dst_pa == NANORT_NRFS_PA && sr[i].copy_len >= 32u &&
            sr[i].src_off + sr[i].copy_len <= head && (sr[i].src_off & 3u) == 0u) {
            uint32_t *d = (uint32_t *)(uintptr_t)(stage + sr[i].src_off);
            if (d[0] == NANORT_NRFS_MAGIC) dir = d;
        }
    if (!dir) return R_APP_HEADER;
    uint32_t doff = dir[6], dsz = dir[7];
    if (doff > ksize || dsz > ksize - doff || dsz < 32u || doff + dsz > head) return R_APP_HEADER;
    uint32_t c = crc32h((const uint8_t *)(uintptr_t)stage, doff, 0u);
    c = crc32h((const uint8_t *)(uintptr_t)(stage + doff + dsz), head - doff - dsz, c);
    if (head < ksize) c = crc32h((const uint8_t *)(uintptr_t)rest, ksize - head, c);
    if (c != dir[5]) return R_APP_CRC;
    dir[2] = stage;
    dir[3] = stage + ksize;
    if (head < ksize) {
        uint32_t n = dir[1];
        if (n == 0u || 32u + 64u * n > dir[7]) return R_APP_HEADER;
        uint32_t *e = dir + 8u + 16u * (n - 1u);
        if (strcmp((const char *)e, ".nanort-split")) return R_APP_FIT;
        e[14] = head;
        e[15] = rest;
    }
    *stage_out = stage; *head_out = head; *rest_out = rest;
    return R_STARTS;
}

/* n31/xboot/stub.S */
static void stub_run(uint32_t stage)
{
    const struct xbot_hdr *h = (const void *)(uintptr_t)(stage + 0x400u);
    const struct xbot_region *r = (const void *)(uintptr_t)(stage + 0x400u + sizeof *h);
    for (uint32_t i = 0; i < h->num_regions; i++) {
        memmove((void *)(uintptr_t)r[i].dst_pa, (void *)(uintptr_t)(stage + r[i].src_off), r[i].copy_len);
        memset((void *)(uintptr_t)(r[i].dst_pa + r[i].copy_len), 0, r[i].zero_len);
    }
    memset((void *)(uintptr_t)h->top_pa, 0, 0x4000u);
}

/* What Linux gets (all regions except the file table) equals the original. */
static int delivered_ok(void)
{
    const struct xbot_hdr *h = (const void *)(g_file + 0x400u);
    const struct xbot_region *r = (const void *)(g_file + 0x400u + sizeof *h);
    for (uint32_t i = 0; i < h->num_regions; i++) {
        if (r[i].dst_pa == NANORT_NRFS_PA) continue;
        if (memcmp((void *)(uintptr_t)r[i].dst_pa, g_file + r[i].src_off, r[i].copy_len)) return 0;
    }
    return 1;
}

/* Damage callback between the app's checks and the stub (memory damage). */
typedef void (*damage_fn)(uint32_t stage, uint32_t head, uint32_t rest, void *arg);

static int run_once(const uint8_t *f, damage_fn dmg, void *arg, uint32_t *stage_out)
{
    uint32_t stage = 0, head = 0, rest = 0;
    memset((void *)(uintptr_t)0x08000000u, 0xa5, 0x04000000u);   /* leftovers of iOS */
    int r = app_load(f, &stage, &head, &rest);
    if (r != R_STARTS) return r;
    if (stage_out) *stage_out = stage;
    if (dmg) dmg(stage, head, rest, arg);
    stub_run(stage);
    g_fail_rgb = 0;
    if (setjmp(g_jb)) return R_SHIM;
    shim_check();
    return R_STARTS;
}

static uint32_t g_rng;
static uint32_t rnd(void) { g_rng = g_rng * 1103515245u + 12345u; return g_rng >> 8; }

static void dmg_mem(uint32_t stage, uint32_t head, uint32_t rest, void *arg)
{
    (void)rest; (void)head; (void)arg;
    uint32_t off = rnd() % g_ksize, n = 1 + rnd() % 16;
    for (uint32_t i = 0; i < n && off + i < g_ksize; i++)
        ((uint8_t *)(uintptr_t)stage)[off + i] ^= (uint8_t)(1 + rnd() % 255);
}

static void dmg_split(uint32_t stage, uint32_t head, uint32_t rest, void *arg)
{
    (void)head; (void)rest; (void)arg;
    /* as if the app had loaded it in two pieces */
    uint32_t *dir = (uint32_t *)(uintptr_t)(stage + ((const struct xbot_region *)(uintptr_t)(stage + 0x414u))[2].src_off);
    uint32_t *e = dir + 8u + 16u * (dir[1] - 1u);
    e[14] = 0x100000u;
    e[15] = 0x0a800000u;
}

int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: see the top of host_linux.c\n"); return 2; }
    if (mmap((void *)(uintptr_t)0x08000000u, 0x04000000u, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)(uintptr_t)0x08000000u) {
        perror("mmap 0x08000000");
        return 2;
    }
    FILE *fp = fopen(argv[1], "rb");
    if (!fp) { perror(argv[1]); return 2; }
    fseek(fp, 0, SEEK_END); g_ksize = (uint32_t)ftell(fp); rewind(fp);
    g_file = malloc(g_ksize);
    if (fread(g_file, 1, g_ksize, fp) != g_ksize) return 2;
    fclose(fp);
    g_app_lo = strtoul(argv[2], 0, 0);
    g_app_hi = strtoul(argv[3], 0, 0);
    const char *mode = argv[4];
    unsigned cnt[R_NREASONS] = { 0 }, bad = 0, n = 0;

    if (!strcmp(mode, "ok") || !strcmp(mode, "split")) {
        uint32_t st = 0;
        int r = run_once(g_file, !strcmp(mode, "split") ? dmg_split : NULL, NULL, &st);
        printf("  app at 0x%08x-0x%08x: bundle placed at 0x%08x: %s%s\n", g_app_lo, g_app_hi, st,
               k_reason[r], r == R_SHIM ? (g_fail_rgb == 0xff8000u ? " (orange: two pieces)" : "") : "");
        if (r == R_STARTS && !delivered_ok()) { printf("  BAD: delivered image differs\n"); return 1; }
        return !strcmp(mode, "split") ? (r == R_SHIM && g_fail_rgb == 0xff8000u ? 0 : 1) : (r == R_STARTS ? 0 : 3);
    }
    if (!strcmp(mode, "sweep")) {
        uint32_t span = g_app_hi - g_app_lo, step = strtoul(argv[5], 0, 0), places = 0, lo_min = ~0u, hi_max = 0;
        for (uint32_t a = 0x08000000u; a + span <= 0x0bd00000u; a += step) {
            uint32_t st = 0;
            g_app_lo = a; g_app_hi = a + span;
            int r = run_once(g_file, NULL, NULL, &st);
            cnt[r]++; n++;
            if (r == R_STARTS) {
                if (!delivered_ok()) bad++;
                if (st < lo_min) lo_min = st;
                if (st > hi_max) hi_max = st;
                places++;
            }
        }
        printf("  app of %u KB at %u places: Linux starts at %u (bundle placed 0x%08x..0x%08x), "
               "does not fit %u, other %u, wrong image %u\n", span / 1024, n, cnt[R_STARTS], lo_min, hi_max,
               cnt[R_APP_FIT], n - cnt[R_STARTS] - cnt[R_APP_FIT], bad);
        return (bad || cnt[R_STARTS] + cnt[R_APP_FIT] != n) ? 1 : 0;
    }
    if (!strcmp(mode, "fuzz") || !strcmp(mode, "fuzz-mem")) {
        unsigned harmless = 0;
        g_rng = strtoul(argv[5], 0, 0);
        n = strtoul(argv[6], 0, 0);
        uint8_t *f = malloc(g_ksize);
        for (unsigned i = 0; i < n; i++) {
            int r;
            memcpy(f, g_file, g_ksize);
            if (!strcmp(mode, "fuzz")) {
                /* damage the file: 1..16 bytes changed, or 16 bytes zeroed */
                uint32_t off = rnd() % g_ksize, k = 1 + rnd() % 16, zero = rnd() & 1;
                if (i % 8 == 0) off = 0x400 + rnd() % 0x60;          /* the XBOT header */
                if (i % 8 == 1) off = g_ksize - 0x1000 + rnd() % 0x1000;  /* the end */
                for (uint32_t j = 0; j < k && off + j < g_ksize; j++)
                    f[off + j] = zero ? 0 : f[off + j] ^ (uint8_t)(1 + rnd() % 255);
                if (!memcmp(f, g_file, g_ksize)) { harmless++; cnt[R_STARTS]++; continue; }
                r = run_once(f, NULL, NULL, NULL);
            } else {
                r = run_once(f, dmg_mem, NULL, NULL);
            }
            cnt[r]++;
            if (r == R_STARTS) {
                if (delivered_ok()) harmless++;
                else bad++;
            }
        }
        printf("  %u runs:", n);
        for (int r = 0; r < R_NREASONS; r++) if (cnt[r]) printf(" %s %u,", k_reason[r], cnt[r]);
        printf(" (of the starts: %u with the image intact, %u with a damaged image)\n", harmless, bad);
        return bad ? 1 : 0;
    }
    return 2;
}
