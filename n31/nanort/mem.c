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

/* ---------- file table (filled in by pack.py) ---------- */
#define NRFS_ADDR 0x0bd00000u
#define NRFS_MAGIC 0x5346524eu /* "NRFS" */
typedef struct { char path[56]; uint32_t addr, size; } nrfs_entry;
typedef struct { uint32_t magic, count, bundle_start, bundle_end, bootargs, pad[3]; nrfs_entry e[]; } nrfs_dir;

const void *nr_file(const char *path, uint32_t *size)
{
    const nrfs_dir *d = (const nrfs_dir *)NRFS_ADDR;
    if (d->magic != NRFS_MAGIC) return 0;
    for (uint32_t i = 0; i < d->count; i++)
        if (!strcmp(d->e[i].path, path)) { if (size) *size = d->e[i].size; return (const void *)d->e[i].addr; }
    return 0;
}

const char *nr_cmdline(void)
{
    const nrfs_dir *d = (const nrfs_dir *)NRFS_ADDR;
    if (d->magic != NRFS_MAGIC || !d->bootargs) return "";
    return (const char *)(d->bootargs + 56);  /* boot_args.CommandLine */
}

/* ---------- heap ---------- */
typedef struct blk { uint32_t size; uint32_t free; struct blk *next; uint32_t pad; } blk;
static blk *s_heap;
extern char __heap_start[];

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
    const nrfs_dir *d = (const nrfs_dir *)NRFS_ADDR;
    int ok = d->magic == NRFS_MAGIC && d->bundle_end;
    uintptr_t bstart = ok ? d->bundle_start : NR_BUNDLE_BASE;
    uintptr_t bend = ok ? d->bundle_end : NR_BUNDLE_BASE;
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
