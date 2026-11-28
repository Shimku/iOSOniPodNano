/* nanort memory: tiny libc pieces, a first-fit heap over all free DRAM, and
 * the read-only file table pack.py puts in the bundle. */
#include "nanort.h"

void *memset(void *d, int c, size_t n)
{
    uint8_t *p = d;
    uint32_t w = (uint8_t)c * 0x01010101u;
    while (n && ((uintptr_t)p & 3)) { *p++ = (uint8_t)c; n--; }
    while (n >= 16) { ((uint32_t *)p)[0] = w; ((uint32_t *)p)[1] = w; ((uint32_t *)p)[2] = w; ((uint32_t *)p)[3] = w; p += 16; n -= 16; }
    while (n--) *p++ = (uint8_t)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *dp = d; const uint8_t *sp = s;
    if ((((uintptr_t)dp | (uintptr_t)sp) & 3) == 0) {
        while (n >= 16) {
            uint32_t a = ((const uint32_t *)sp)[0], b = ((const uint32_t *)sp)[1];
            uint32_t c = ((const uint32_t *)sp)[2], e = ((const uint32_t *)sp)[3];
            ((uint32_t *)dp)[0] = a; ((uint32_t *)dp)[1] = b; ((uint32_t *)dp)[2] = c; ((uint32_t *)dp)[3] = e;
            dp += 16; sp += 16; n -= 16;
        }
    }
    while (n--) *dp++ = *sp++;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *dp = d; const uint8_t *sp = s;
    if (dp <= sp || dp >= sp + n) return memcpy(d, s, n);
    while (n--) dp[n] = sp[n];
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}

size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (uint8_t)*a - (uint8_t)*b; }
int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) { if (*a != *b || !*a) return (uint8_t)*a - (uint8_t)*b; }
    return 0;
}

/* ---------- file table (filled in by pack.py) ----------
 * The table is copied to 0x0bd00000 by the xboot stub. File offsets are
 * relative to the bundle start, which the loader writes into the table:
 * pack.py for the emulator, the iOS NanoApp on an iPod (it picks a free
 * place in memory when it loads the bundle). */
#define NRFS_ADDR 0x0bd00000u
#define NRFS_MAGIC 0x5346524eu /* "NRFS" */
#define XBOT_MAGIC 0x544f4258u /* "XBOT" */
typedef struct { char path[56]; uint32_t off, size; } nrfs_entry;
typedef struct {
    uint32_t magic, count, bundle_start, bundle_end, bootargs;
    uint32_t crc;               /* CRC-32 of the bundle without the table */
    uint32_t dir_off, dir_size; /* where the table sits in the bundle */
    nrfs_entry e[];
} nrfs_dir;

static int s_checked_ok;
extern char __heap_start[];

#define SPLIT_NAME ".nanort-split"

static nrfs_entry *split_entry(const nrfs_dir *d)
{
    if (d->magic != NRFS_MAGIC || d->dir_size < 32 || d->dir_size > 0x10000u ||
        d->count == 0 || d->count > (d->dir_size - 32) / sizeof(nrfs_entry))
        return 0;
    nrfs_entry *e = (nrfs_entry *)&d->e[d->count - 1];
    return strcmp(e->path, SPLIT_NAME) ? 0 : e;
}

/* A loader that could not find one free block for the whole bundle (the iOS
 * NanoApp sits in the middle of memory while it loads) puts the head where
 * the bundle belongs and the rest elsewhere: entry ".nanort-split" holds the
 * head length (off) and where the rest is (size). RetailOS and the NanoApp
 * are gone now, so move the rest next to the head. Called before
 * nr_bundle_check, which then checks the CRC of the joined bundle.
 * Returns 0 if there was nothing to do or the move was done, else
 * NR_BUNDLE_BAD_PLACE (nothing is moved). */
int nr_bundle_gather(void)
{
    nrfs_dir *d = (nrfs_dir *)NRFS_ADDR;
    nrfs_entry *e = split_entry(d);
    if (!e || (e->off == 0 && e->size == 0))
        return 0;
    uint32_t bs = d->bundle_start, be = d->bundle_end, head = e->off, src = e->size;
    uint32_t lo = (uint32_t)(uintptr_t)__heap_start;
    if ((bs & 0xfffu) || (be & 0xfffu) || be <= bs || bs < lo || be > NR_RESERVED)
        return NR_BUNDLE_BAD_PLACE;
    uint32_t total = be - bs;
    if ((head & 0xfffu) || head == 0 || head >= total || head < d->dir_off + d->dir_size ||
        d->dir_off + d->dir_size > total)
        return NR_BUNDLE_BAD_PLACE;
    uint32_t rest = total - head;
    if ((src & 0xfffu) || src < lo || src > NR_RESERVED || rest > NR_RESERVED - src)
        return NR_BUNDLE_BAD_PLACE;
    /* the rest may not have been loaded over the head */
    if (src < bs + head && bs < src + rest)
        return NR_BUNDLE_BAD_PLACE;
    nr_printf("[nanort] joining the bundle: %u KiB from %08x to %08x\n", rest / 1024u, src, bs + head);
    memmove((void *)(uintptr_t)(bs + head), (const void *)(uintptr_t)src, rest);
    e->off = 0;
    e->size = 0;
    return 0;
}

static uint32_t crc32(const uint8_t *p, uint32_t n, uint32_t c)
{
    static uint32_t t[256];
    if (!t[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = (v & 1) ? 0xedb88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
    c = ~c;
    while (n--) c = t[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}

extern char __heap_start[];

int nr_bundle_check(void)
{
    const nrfs_dir *d = (const nrfs_dir *)NRFS_ADDR;
    s_checked_ok = 0;
    if (d->magic != NRFS_MAGIC || d->dir_size < 32 || d->dir_size > 0x10000u ||
        d->count > (d->dir_size - 32) / sizeof(nrfs_entry))
        return NR_BUNDLE_NO_TABLE;
    uint32_t bs = d->bundle_start, be = d->bundle_end;
    if ((bs & 0xfffu) || be <= bs || bs < (uint32_t)(uintptr_t)__heap_start || be > NR_RESERVED ||
        d->dir_off + d->dir_size > be - bs || be - bs < 0x1000u)
        return NR_BUNDLE_BAD_PLACE;
    if (*(const uint32_t *)(uintptr_t)(bs + 0x400u) != XBOT_MAGIC ||
        *(const uint32_t *)(uintptr_t)(bs + d->dir_off) != NRFS_MAGIC)
        return NR_BUNDLE_BAD_PLACE;
    const nrfs_entry *sp = split_entry(d);
    if (sp && (sp->off || sp->size))
        return NR_BUNDLE_BAD_PLACE;     /* loaded in two pieces and not joined */
    for (uint32_t i = 0; i < d->count; i++) {
        const nrfs_entry *f = &d->e[i];
        if (f->path[55] || f->off > be - bs || f->size > be - bs - f->off)
            return NR_BUNDLE_DAMAGED;
    }
    uint32_t c = crc32((const uint8_t *)(uintptr_t)bs, d->dir_off, 0);
    uint32_t tail = d->dir_off + d->dir_size;
    c = crc32((const uint8_t *)(uintptr_t)(bs + tail), (be - bs) - tail, c);
    if (c != d->crc) {
        nr_printf("[nanort] bundle CRC %08x, expected %08x\n", c, d->crc);
        return NR_BUNDLE_DAMAGED;
    }
    s_checked_ok = 1;
    return NR_BUNDLE_OK;
}

const void *nr_file(const char *path, uint32_t *size)
{
    const nrfs_dir *d = (const nrfs_dir *)NRFS_ADDR;
    if (!s_checked_ok) return 0;        /* nothing is handed out from a bad bundle */
    for (uint32_t i = 0; i < d->count; i++)
        if (!strcmp(d->e[i].path, path)) {
            if (size) *size = d->e[i].size;
            return (const void *)(uintptr_t)(d->bundle_start + d->e[i].off);
        }
    return 0;
}

const char *nr_cmdline(void)
{
    const nrfs_dir *d = (const nrfs_dir *)NRFS_ADDR;
    if (d->magic != NRFS_MAGIC || d->bootargs < NR_RESERVED || d->bootargs > 0x0bf00000u - 0x400u ||
        (d->bootargs & 3u))
        return "";
    return (const char *)(uintptr_t)(d->bootargs + 56);  /* boot_args.CommandLine */
}

/* ---------- heap ---------- */
typedef struct blk { uint32_t size; uint32_t free; struct blk *next; uint32_t pad; } blk;
static blk *s_heap;

static void add_arena(uintptr_t lo, uintptr_t hi, blk **tail)
{
    lo = (lo + 15) & ~15u; hi &= ~15u;
    if (hi <= lo + 2 * sizeof(blk)) return;
    blk *b = (blk *)lo;
    b->size = hi - lo - sizeof(blk); b->free = 1; b->next = 0;
    if (*tail) (*tail)->next = b; else s_heap = b;
    *tail = b;
}

static void heap_init(void)
{
    /* If the bundle did not check out, its place is unknown: keep the heap
     * below the lowest place a loader may use, so nothing is overwritten. */
    const nrfs_dir *d = (const nrfs_dir *)NRFS_ADDR;
    int ok = s_checked_ok;
    uintptr_t bstart = ok ? d->bundle_start : (uintptr_t)__heap_start + 0x100000u;
    uintptr_t bend = ok ? d->bundle_end : NR_RESERVED;
    blk *tail = 0;
    add_arena((uintptr_t)__heap_start, bstart, &tail);
    add_arena((bend + 4095) & ~4095u, NR_RESERVED, &tail);
}

/* Blocks are only merged with a free neighbour in the same arena. */
static int adjacent(const blk *a, const blk *b) { return (const uint8_t *)a + sizeof(blk) + a->size == (const uint8_t *)b; }

void *nr_alloc(uint32_t n)
{
    if (!s_heap) heap_init();
    n = (n + 15) & ~15u;
    for (blk *b = s_heap; b; b = b->next) {
        if (!b->free || b->size < n) continue;
        if (b->size >= n + sizeof(blk) + 64) {
            blk *r = (blk *)((uint8_t *)b + sizeof(blk) + n);
            r->size = b->size - n - sizeof(blk); r->free = 1; r->next = b->next;
            b->size = n; b->next = r;
        }
        b->free = 0;
        return b + 1;
    }
    return 0;
}

void nr_free(void *p)
{
    if (!p) return;
    blk *b = (blk *)p - 1;
    b->free = 1;
    for (blk *c = s_heap; c; c = c->next)
        while (c->free && c->next && c->next->free && adjacent(c, c->next)) {
            c->size += sizeof(blk) + c->next->size;
            c->next = c->next->next;
        }
}

uint32_t nr_heap_free(void)
{
    if (!s_heap) heap_init();
    uint32_t t = 0;
    for (blk *b = s_heap; b; b = b->next) if (b->free) t += b->size;
    return t;
}

uint32_t nr_heap_largest(void)
{
    if (!s_heap) heap_init();
    uint32_t m = 0;
    for (blk *b = s_heap; b; b = b->next) if (b->free && b->size > m) m = b->size;
    return m;
}
