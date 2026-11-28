/* Host test for nanort's bundle check, file table and heap under iPod-like
 * conditions: the 64 MiB DRAM window 0x08000000-0x0bffffff is mapped at the
 * same addresses on this computer, mem.c is compiled unchanged, and a copy
 * of the iOS NanoApp's loading rules (NanoApps apps/ios/ios.c, nanort_stage:
 * header checks, place picking, table patch, CRC) plus the xboot stub's
 * copy/zero steps load the bundle as on an iPod.
 *
 *   host_bundle BUNDLE APP_LO APP_HI ok
 *   host_bundle BUNDLE APP_LO APP_HI fuzz|fuzz-nanort SEED COUNT
 * fuzz: COUNT runs, each with a random cut-off or corrupted bytes in the
 * file, each in its own process. fuzz-nanort: the file is fine but memory is
 * damaged after the NanoApp's checks, to test nanort's own check. Linked with --defsym=__heap_start=<from the ELF>. */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define DRAM_LO 0x08000000u
#define DRAM_SZ 0x04000000u
#define LO_PA   0x08000000u
#define HI_PA   0x0bd00000u
#define NRFS_PA 0x0bd00000u

int nr_bundle_check(void);
const void *nr_file(const char *path, uint32_t *size);
void *nr_alloc(uint32_t n);
uint32_t nr_heap_free(void);
uint32_t nr_heap_largest(void);
const char *nr_cmdline(void);
extern char __heap_start[];
void nr_printf(const char *f, ...) { (void)f; }

struct xh { uint32_t magic, entry, bootargs, top, n; };
struct xr { uint32_t dst, src, copy, zero; };
typedef struct { char path[56]; uint32_t off, size; } ent;

static uint8_t *g_file; static uint32_t g_size;
static uint32_t g_app_lo, g_app_hi;

/* same as nanort_crc32 in the NanoApp */
static uint32_t crc32(uint32_t c, const uint8_t *p, uint32_t n)
{
    static uint32_t t[256];
    if (!t[1])
        for (uint32_t i = 0; i < 256u; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1u) ? 0xedb88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
    c = ~c;
    while (n--) c = t[(c ^ *p++) & 0xffu] ^ (c >> 8);
    return ~c;
}

static int ov(uint32_t a, uint32_t al, uint32_t b, uint32_t bl) { return a < b + bl && b < a + al; }

#define FAIL(...) do { fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); _exit(10); } while (0)

/* returns the stage address, or 0 where the NanoApp shows a colour and restarts */
static uint32_t load(const uint8_t *data, uint32_t ksize)
{
    if (ksize < 0x2000u || ksize > HI_PA - LO_PA) return 0;
    const struct xh *h = (const void *)(data + 0x400);
    const struct xr *r = (const void *)(data + 0x400 + sizeof *h);
    uint32_t nreg = h->n;
    if (h->magic != 0x544f4258u || nreg == 0 || nreg > 32) return 0;
    for (uint32_t i = 0; i < nreg; i++) {
        uint32_t end = r[i].dst + r[i].copy + r[i].zero;
        if (((r[i].dst | r[i].src | r[i].copy | r[i].zero) & 3u) || r[i].dst < LO_PA || end > 0x0c000000u ||
            end < r[i].dst || r[i].src > ksize || r[i].copy > ksize - r[i].src) return 0;
    }
    if (h->entry < LO_PA || h->entry >= HI_PA || (h->entry & 3u) || h->top < HI_PA ||
        h->top > 0x0c000000u - 0x4000u || (h->top & 0x3fffu)) return 0;
    uint32_t lo = g_app_lo > 0x200000u ? g_app_lo - 0x200000u : 0, hi = g_app_hi + 0x200000u, st = 0;
    uint32_t img_end = LO_PA, best = 0;
    for (uint32_t i = 0; i < nreg; i++)
        if (r[i].dst < HI_PA && r[i].dst + r[i].copy + r[i].zero > img_end) img_end = r[i].dst + r[i].copy + r[i].zero;
    for (uint32_t c = LO_PA; c + ksize <= HI_PA && c >= LO_PA; c += 0x100000u) {
        if (ov(c, ksize, lo, hi - lo) || ov(c, ksize, h->top, 0x4000u)) continue;
        int bad = 0;
        for (uint32_t i = 0; i < nreg && !bad; i++) bad = ov(c, ksize, r[i].dst, r[i].copy + r[i].zero);
        if (bad) continue;
        uint32_t below = c > img_end ? c - img_end : 0, above = HI_PA - (c + ksize);
        uint32_t room = below > above ? below : above;
        if (!st || room > best) { st = c; best = room; }
    }
    if (!st) return 0;
    uint8_t *s = (uint8_t *)(uintptr_t)st;
    memcpy(s, data, ksize);
    uint32_t *dir = 0;
    for (uint32_t i = 0; i < nreg; i++)
        if (r[i].dst == NRFS_PA && r[i].copy >= 32 && r[i].src + r[i].copy <= ksize && !(r[i].src & 3) &&
            *(uint32_t *)(s + r[i].src) == 0x5346524eu) dir = (uint32_t *)(s + r[i].src);
    if (!dir) return 0;
    uint32_t doff = dir[6], dsz = dir[7];
    if (doff > ksize || dsz > ksize - doff || dsz < 32) return 0;
    uint32_t c = crc32(0, s, doff);
    c = crc32(c, s + doff + dsz, ksize - doff - dsz);
    if (c != dir[5]) return 0;
    dir[2] = st; dir[3] = st + ksize;
    /* the xboot stub (stub.S) */
    for (uint32_t i = 0; i < nreg; i++) {
        if (ov(r[i].dst, r[i].copy + r[i].zero, st, ksize)) FAIL("stub would write over the bundle");
        memmove((void *)(uintptr_t)r[i].dst, s + r[i].src, r[i].copy);
        memset((void *)(uintptr_t)(r[i].dst + r[i].copy), 0, r[i].zero);
    }
    memset((void *)(uintptr_t)h->top, 0, 0x4000);
    return st;
}

static void heap_walk(uint32_t bs, uint32_t be, int ok)
{
    uint32_t img_end = (uint32_t)(uintptr_t)__heap_start;
    void *p;
    while ((p = nr_alloc(64 * 1024)) || (p = nr_alloc(1024)) || (p = nr_alloc(16))) {
        uint32_t a = (uint32_t)(uintptr_t)p;
        if (a < img_end) FAIL("heap block %08x inside the image", a);
        if (a + 16 > HI_PA) FAIL("heap block %08x in the reserved area", a);
        if (ok && ov(a, 16, bs, be - bs)) FAIL("heap block %08x inside the bundle", a);
        if (!ok && a >= img_end + 0x100000u) FAIL("heap after a failed check reaches %08x", a);
        memset(p, 0xa5, 16);
    }
}

static int g_after;  /* fuzz-nanort: damage memory after the NanoApp's checks */

static int one(const uint8_t *data, uint32_t size, int verbose)
{
    memset((void *)(uintptr_t)DRAM_LO, 0x5c, DRAM_SZ);   /* old iPod memory */
    uint32_t st = load(data, size);
    if (!st) return 20;
    if (g_after) {
        int kind = rand() % 3;
        uint8_t *b = (uint8_t *)(uintptr_t)st;
        if (kind == 0) b[(uint32_t)rand() % size] ^= 1u << (rand() % 8);
        else if (kind == 1) ((uint8_t *)(uintptr_t)NRFS_PA)[(uint32_t)rand() % 64u] ^= 1u << (rand() % 8);
        else ((uint8_t *)(uintptr_t)NRFS_PA)[(uint32_t)rand() % 0x1000u] = (uint8_t)rand();
    }
    int rc = nr_bundle_check();
    const uint32_t *d = (const uint32_t *)(uintptr_t)NRFS_PA;
    uint32_t bs = d[2], be = d[3];
    if (rc == 0) {
        if (bs != st || be != st + size) FAIL("table does not point at the loaded bundle");
        const ent *e = (const ent *)(d + 8);
        for (uint32_t i = 0; i < d[1]; i++) {
            uint32_t n;
            const uint8_t *f = nr_file(e[i].path, &n);
            if (!f || (uint32_t)(uintptr_t)f < bs || (uint32_t)(uintptr_t)f + n > be) FAIL("file %s outside the bundle", e[i].path);
            if (memcmp(f, g_file + ((uint32_t)(uintptr_t)f - bs), n)) FAIL("file %s does not match", e[i].path);
            if (verbose) printf("  file %-28s %9u bytes at %08x\n", e[i].path, n, (uint32_t)(uintptr_t)f);
        }
        const char *cl = nr_cmdline();
        if (*cl && ((uint32_t)(uintptr_t)cl < HI_PA || (uint32_t)(uintptr_t)cl >= 0x0bf00000u))
            FAIL("command line read from %08x", (uint32_t)(uintptr_t)cl);
        if (verbose) printf("  bundle at %08x-%08x, heap free %u KB, largest block %u KB\n",
                            bs, be, nr_heap_free() / 1024, nr_heap_largest() / 1024);
    } else {
        if (nr_file("/Apps/Data/TinyLLM/model.bin", 0)) FAIL("file handed out from a bad bundle");
        if (verbose) printf("  nanort check said %d, heap free %u KB\n", rc, nr_heap_free() / 1024);
    }
    heap_walk(bs, be, rc == 0);
    if (rc == 0 && nr_bundle_check() != 0) FAIL("heap use damaged the bundle");
    return rc;
}

int main(int argc, char **argv)
{
    if (argc < 5) return 2;
    FILE *fp = fopen(argv[1], "rb");
    if (!fp) return 2;
    fseek(fp, 0, SEEK_END); g_size = ftell(fp); fseek(fp, 0, SEEK_SET);
    g_file = malloc(g_size);
    if (fread(g_file, 1, g_size, fp) != g_size) return 2;
    fclose(fp);
    g_app_lo = strtoul(argv[2], 0, 0); g_app_hi = strtoul(argv[3], 0, 0);
    if (mmap((void *)(uintptr_t)DRAM_LO, DRAM_SZ, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)(uintptr_t)DRAM_LO) {
        perror("mmap"); { char b[256]; snprintf(b, sizeof b, "cat /proc/%d/maps >&2", getpid()); system(b); } return 2;
    }
    if (!strcmp(argv[4], "ok")) {
        int rc = one(g_file, g_size, 1);
        if (rc == 20) { printf("  the NanoApp would not load it (colour screen, restart)\n"); return 3; }
        if (rc) { printf("FAIL: good bundle rejected (%d)\n", rc); return 1; }
        printf("PASS\n");
        return 0;
    }
    g_after = !strcmp(argv[4], "fuzz-nanort");
    unsigned seed = strtoul(argv[5], 0, 0), count = strtoul(argv[6], 0, 0);
    unsigned res[4] = {0}, refused = 0;
    srand(seed);
    uint8_t *buf = malloc(g_size);
    for (unsigned it = 0; it < count; it++) {
        memcpy(buf, g_file, g_size);
        uint32_t size = g_size;
        int kind = rand() % 4;
        if (kind == 0) size = 0x1000u + (uint32_t)rand() % (g_size - 0x1000u);
        else if (kind == 1) buf[(uint32_t)rand() % 0x1000u] ^= 1u << (rand() % 8);
        else if (kind == 2) buf[(uint32_t)rand() % g_size] ^= 1u << (rand() % 8);
        else for (int k = 0; k < 8; k++) buf[(uint32_t)rand() % g_size] = (uint8_t)rand();
        if (g_after) { memcpy(buf, g_file, g_size); size = g_size; }
        pid_t pid = fork();
        if (pid == 0) { srand(seed * 7919u + it); _exit(one(buf, size, 0)); }
        int stt; waitpid(pid, &stt, 0);
        if (WIFSIGNALED(stt)) { fprintf(stderr, "FAIL: crash (signal %d) on run %u kind %d\n", WTERMSIG(stt), it, kind); return 1; }
        int c = WEXITSTATUS(stt);
        if (c == 10) { fprintf(stderr, "  (run %u kind %d)\n", it, kind); return 1; }
        if (c > 3 && c != 20) { fprintf(stderr, "FAIL: exit %d on run %u\n", c, it); return 1; }
        if (c == 20) refused++; else res[c]++;
        if (c == 0 && !g_after && (size != g_size || memcmp(buf, g_file, size))) {
            fprintf(stderr, "FAIL: changed bundle accepted (run %u kind %d)\n", it, kind); return 1;
        }
    }
    printf("  %u runs: accepted with every file intact %u, stopped by the NanoApp %u, "
           "stopped by nanort: no table %u, wrong place %u, damaged %u\nPASS\n",
           count, res[0], refused, res[1], res[2], res[3]);
    return 0;
}
