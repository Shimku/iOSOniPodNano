/*
 * n31_zpager.c -- In-RAM LZ4 VM Page Compressor (Default Memory Manager) for N31 (S5L8740, 64 MiB).
 *
 * Plugs directly into XNU's native memory_manager_default / memory_object_pager_ops_t UPL path:
 *  - Cold dirty anonymous pages are LZ4-compressed in-RAM into 4 KiB direct-grabbed slab pages
 *    (zero disk/NAND I/O, zero kalloc inside pageout/pagein -> deadlock-free!).
 *  - All-zero pages take 0 bytes of slab RAM.
 *  - On page-in (memory_object_data_request), pages decompress directly into phys_to_virt(pnum<<12)
 *    in ~12 us (~80x faster than a NAND page fault) and their compressed slot is freed immediately.
 *  - On object termination (process exit / vm_deallocate), all slots are freed in O(k) and empty
 *    slab pages are returned immediately to XNU via vm_page_release().
 */

#include <mach/kern_return.h>
#include <mach/memory_object_control.h>
#include <mach/memory_object_types.h>
#include <mach/upl.h>
#include <mach/vm_prot.h>
#include <mach/host_priv.h>

#include <kern/host.h>
#include <kern/ipc_kobject.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <kern/misc_protos.h>
#include <kern/zalloc.h>

#include <ipc/ipc_port.h>
#include <vm/memory_object.h>
#include <vm/vm_kern.h>
#include <vm/vm_page.h>
#include <vm/vm_pageout.h>
#include <vm/vm_protos.h>
#include <pexpert/pexpert.h>
#include <arm/pmap.h>

#include <vm/n31_zpager.h>

extern void *memcpy(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern void bzero(void *, size_t);
extern vm_offset_t io_map_spec(vm_map_offset_t phys_addr, vm_size_t size, unsigned int flags);

/* ============================================================================
 * 1. Compact Pure-Integer LZ4 Block Compressor & Decompressor (4 KiB Pages)
 *    Zero VFP, zero heap alloc, fits entirely in Cortex-A5 32 KiB L1 D-cache.
 * ============================================================================ */

#define LZ4_HASH_LOG   10u
#define LZ4_HASH_SIZE  (1u << LZ4_HASH_LOG)
#define LZ4_MIN_MATCH  4u
#define LZ4_MFLIMIT    12u
#define LZ4_LASTLIT    5u

static inline __attribute__((always_inline)) uint32_t lz4_rd32(const uint8_t *p)
{
    uint32_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return v;
}

static inline __attribute__((always_inline)) uint32_t lz4_hash4(uint32_t v)
{
    return (v * 2654435761u) >> (32u - LZ4_HASH_LOG);
}

static uint16_t gLz4Htab[LZ4_HASH_SIZE];

/* Compress 4096 bytes from src into dst (capacity dst_cap <= 2046).
 * Uses ARMv7 unaligned 32-bit loads + standard LZ4 acceleration skip-step
 * + 32-bit match-extension for ~5x faster compression on Cortex-A5.
 * Returns compressed byte count (1..dst_cap) or 0 if incompressible. */
static uint32_t n31_lz4_compress_4k(const uint8_t *src, uint8_t *dst, uint32_t dst_cap)
{
    const uint32_t src_len = 4096u;
    const uint32_t mflimit = src_len - LZ4_MFLIMIT;
    const uint32_t matchlimit = src_len - LZ4_LASTLIT;

    /* 0xFFFF = empty hash slot */
    memset(gLz4Htab, 0xff, sizeof(gLz4Htab));

    uint32_t ip = 0;
    uint32_t anchor = 0;
    uint32_t op = 0;

    while (ip < mflimit) {
        uint32_t v = lz4_rd32(src + ip);
        uint32_t h = lz4_hash4(v);
        uint32_t ref = gLz4Htab[h];
        gLz4Htab[h] = (uint16_t)ip;

        if (ref == 0xffffu || ip <= ref || (ip - ref) > 4095u || lz4_rd32(src + ref) != v) {
            ip += 1u + ((ip - anchor) >> 6);
            continue;
        }

        /* Emit literals [anchor .. ip) */
        uint32_t lit_len = ip - anchor;
        uint32_t extra_lit = (lit_len >= 15u) ? (1u + (lit_len - 15u) / 255u) : 0u;
        if (op + 1u + extra_lit + lit_len + 2u >= dst_cap)
            return 0;

        uint32_t tok_pos = op++;
        if (lit_len >= 15u) {
            dst[tok_pos] = 0xf0u;
            uint32_t rem = lit_len - 15u;
            while (rem >= 255u) { dst[op++] = 255u; rem -= 255u; }
            dst[op++] = (uint8_t)rem;
        } else {
            dst[tok_pos] = (uint8_t)(lit_len << 4);
        }
        if (lit_len) {
            memcpy(dst + op, src + anchor, lit_len);
            op += lit_len;
        }

        /* Emit 16-bit LE match offset */
        uint32_t off = ip - ref;
        dst[op++] = (uint8_t)(off & 0xffu);
        dst[op++] = (uint8_t)((off >> 8) & 0xffu);

        /* Measure match length (32-bit word step, then tail bytes) */
        uint32_t mlen = LZ4_MIN_MATCH;
        while (ip + mlen + 4u <= matchlimit) {
            uint32_t diff = lz4_rd32(src + ref + mlen) ^ lz4_rd32(src + ip + mlen);
            if (diff != 0u) {
                mlen += (uint32_t)(__builtin_ctz(diff) >> 3);
                goto match_done;
            }
            mlen += 4u;
        }
        while (ip + mlen < matchlimit && src[ref + mlen] == src[ip + mlen])
            mlen++;
match_done:

        uint32_t enc_mlen = mlen - LZ4_MIN_MATCH;
        if (enc_mlen >= 15u) {
            dst[tok_pos] |= 0x0fu;
            uint32_t rem = enc_mlen - 15u;
            while (rem >= 255u) {
                if (op >= dst_cap) return 0;
                dst[op++] = 255u;
                rem -= 255u;
            }
            if (op >= dst_cap) return 0;
            dst[op++] = (uint8_t)rem;
        } else {
            dst[tok_pos] |= (uint8_t)enc_mlen;
        }

        ip += mlen;
        anchor = ip;
        if (ip < mflimit && ip >= 2u) {
            gLz4Htab[lz4_hash4(lz4_rd32(src + ip - 2u))] = (uint16_t)(ip - 2u);
        }
    }

    /* Emit final trailing literals */
    uint32_t last_lit = src_len - anchor;
    uint32_t extra_lit = (last_lit >= 15u) ? (1u + (last_lit - 15u) / 255u) : 0u;
    if (op + 1u + extra_lit + last_lit > dst_cap)
        return 0;

    if (last_lit >= 15u) {
        dst[op++] = 0xf0u;
        uint32_t rem = last_lit - 15u;
        while (rem >= 255u) { dst[op++] = 255u; rem -= 255u; }
        dst[op++] = (uint8_t)rem;
    } else {
        dst[op++] = (uint8_t)(last_lit << 4);
    }
    if (last_lit) {
        memcpy(dst + op, src + anchor, last_lit);
        op += last_lit;
    }
    return op;
}

/* Match copy where source and destination overlap (off < mlen): the bytes
 * repeat with period off. Kept out of line so the main decode loop stays small. */
static __attribute__((noinline)) void n31_lz4_copy_overlap(uint8_t *dst, uint32_t op, uint32_t off, uint32_t mlen)
{
    if (mlen < 16u) {
        /* Short match: a plain byte loop is cheapest */
        for (uint32_t k = 0; k < mlen; k++, op++)
            dst[op] = dst[op - off];
    } else if (off == 1u) {
        /* Run of one byte value (zero-filled or solid-colour data) */
        memset(dst + op, dst[op - 1u], mlen);
    } else {
        /* The pattern repeats every off bytes. Copy the first bytes one at a time
         * until at least 4 bytes of pattern sit behind op, then copy 4 bytes at a
         * time from dist bytes back, where dist is a multiple of off and >= 4, so
         * every word read is already written. */
        uint32_t dist = off;
        while (dist < 4u) dist += off;
        uint32_t end = op + mlen;
        uint32_t head = dist - off;
        for (uint32_t k = 0; k < head; k++, op++)
            dst[op] = dst[op - off];
        if (dist == 4u) {
            /* Period 2 or 4: the same word repeats */
            uint32_t w;
            __builtin_memcpy(&w, dst + op - 4u, 4);
            while (op + 4u <= end) {
                __builtin_memcpy(dst + op, &w, 4);
                op += 4u;
            }
        } else {
            while (op + 4u <= end) {
                uint32_t w;
                __builtin_memcpy(&w, dst + op - dist, 4);
                __builtin_memcpy(dst + op, &w, 4);
                op += 4u;
            }
        }
        while (op < end) {
            dst[op] = dst[op - off];
            op++;
        }
    }
}

/* Decompress LZ4 block into 4096-byte dst. Returns 4096 on success, -1 on error. */
static int n31_lz4_decompress_4k(const uint8_t *src, uint32_t src_len, uint8_t *dst)
{
    uint32_t ip = 0;
    uint32_t op = 0;

    while (ip < src_len) {
        uint8_t tok = src[ip++];
        uint32_t lit_len = (uint32_t)(tok >> 4);
        if (lit_len == 15u) {
            uint8_t b;
            do {
                if (ip >= src_len) return -1;
                b = src[ip++];
                lit_len += b;
            } while (b == 255u);
        }
        if (ip + lit_len > src_len || op + lit_len > 4096u)
            return -1;
        if (lit_len) {
            memcpy(dst + op, src + ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }
        if (ip >= src_len)
            break;

        if (ip + 2u > src_len)
            return -1;
        uint32_t off = (uint32_t)src[ip] | ((uint32_t)src[ip + 1u] << 8);
        ip += 2u;
        if (off == 0u || off > op)
            return -1;

        uint32_t mlen = (uint32_t)(tok & 0x0fu) + LZ4_MIN_MATCH;
        if ((tok & 0x0fu) == 15u) {
            uint8_t b;
            do {
                if (ip >= src_len) return -1;
                b = src[ip++];
                mlen += b;
            } while (b == 255u);
        }
        if (op + mlen > 4096u)
            return -1;

        uint32_t mpos = op - off;
        if (off >= mlen) {
            memcpy(dst + op, dst + mpos, mlen);
            op += mlen;
        } else {
            n31_lz4_copy_overlap(dst, op, off, mlen);
            op += mlen;
        }
    }
    return (op == 4096u) ? 4096 : -1;
}

static boolean_t n31_page_is_zero(const uint8_t *src)
{
    const uint64_t *q = (const uint64_t *)src;
    uint64_t acc = 0;
    for (uint32_t i = 0; i < 4096u / 8u; i += 4u) {
        acc |= q[i] | q[i + 1u] | q[i + 2u] | q[i + 3u];
        if (acc != 0ULL) return FALSE;
    }
    return TRUE;
}

/* ============================================================================
 * 2. Size-Classed 4 KiB Direct-Grabbed Slab Pool + Fixed Entry Hash Table
 * ============================================================================ */

#define ZCLS_COUNT       7u
#define ZCLS_RAW         6u
#define ZMAX_COMP_BYTES  2046u
#define ZSLAB_MAX        3072u   /* Up to 12 MiB compressed pool (~40+ MiB virtual RAM) */
#define ZENTRY_MAX       12286u  /* Up to ~48 MiB virtual anonymous pages */
#define ZHASH_BUCKETS    8192u   /* Power of 2 */
#define ZNONE            0xffffu
#define ZHANDLE_ZERO     0xffffffffu

static const uint16_t kClsStride[ZCLS_COUNT] = { 128u, 256u, 512u, 816u, 1360u, 2048u, 4096u };
static const uint8_t  kClsCap[ZCLS_COUNT]    = {  32u,  16u,   8u,   5u,    3u,    2u,    1u };

struct zslab {
    vm_page_t page;
    uint8_t  *ext_va;
    uint32_t  free_mask;
    uint16_t  next;
    uint16_t  prev;
    uint8_t   cls;
    uint8_t   used;
    uint16_t  in_partial;
};

struct zentry {
    uint32_t obj_id;
    uint32_t page_idx;
    uint32_t handle;
    uint16_t hash_next;
    uint16_t obj_next;
    uint16_t obj_prev;
    uint16_t pad;
};

typedef struct n31_zobj {
    struct ipc_object_header pager_header;
    memory_object_pager_ops_t pager_ops;
    memory_object_control_t  control;
    uint32_t                 obj_id;
    uint32_t                 ref_count;
    uint16_t                 head_entry;
    uint16_t                 terminated;
} *n31_zobj_t;

static lck_grp_t      *gZpLckGrp = NULL;
static lck_mtx_t       gZpLock;
static ipc_port_t      gZpDmmPort = IPC_PORT_NULL;
static boolean_t       gZpEnabled = FALSE;
static uint32_t        gZpNextObjId = 1u;
static uint32_t        gZpMaxSlabs = 2560u; /* Default cap: 10 MiB compressed slabs */

static struct zslab   *gSlabs = NULL;
static struct zentry  *gEntries = NULL;
static uint16_t       *gBuckets = NULL;
static uint16_t        gFreeSlabHead = ZNONE;
static uint16_t        gFreeEntryHead = ZNONE;
static uint16_t        gPartialHead[ZCLS_COUNT];
static uint8_t         gCompTmp[2048u];

/* Zero-cost external DRAM slab pool (outside XNU's 62 MiB managed RAM):
 *  - 0x0be68000..0x0befffff: 608 KiB (152 pages: dead ios4boot scratch + consumed NAND manifest)
 *  - 0x0bf40000..0x0bfbffff: 512 KiB (128 pages: unused top-of-DRAM below N31_NAND_DMA_PHYS)
 *  - 0x0bfc4000..0x0bffffff: 240 KiB ( 60 pages: unused top-of-DRAM above N31_NAND_DMA_PHYS+16K)
 * Total: 340 free write-back cached physical pages (1,360 KiB -> ~4.4 MiB LZ4-compressed RAM!). */
#define ZEXT_POOL_MAX    352u
static uint8_t        *gExtPool[ZEXT_POOL_MAX];
static uint32_t        gExtFreeCount = 0u;
static uint32_t        gExtTotalCount = 0u;

static struct n31_zpager_stats gZpStats;

static inline uint32_t zhash_idx(uint32_t obj_id, uint32_t page_idx)
{
    uint32_t h = (obj_id * 2654435761u) ^ (page_idx * 2246822519u);
    h ^= (h >> 13);
    return h & (ZHASH_BUCKETS - 1u);
}

static inline uint8_t zcls_for_len(uint32_t len)
{
    if (len == 4096u) return ZCLS_RAW;
    for (uint8_t c = 0; c < ZCLS_RAW; c++) {
        if (len <= kClsStride[c]) return c;
    }
    return ZCLS_COUNT;
}

static void zslab_partial_push(uint16_t si)
{
    struct zslab *s = &gSlabs[si];
    if (s->in_partial) return;
    uint8_t c = s->cls;
    uint16_t old = gPartialHead[c];
    s->prev = ZNONE;
    s->next = old;
    if (old != ZNONE) gSlabs[old].prev = si;
    gPartialHead[c] = si;
    s->in_partial = 1u;
}

static void zslab_partial_remove(uint16_t si)
{
    struct zslab *s = &gSlabs[si];
    if (!s->in_partial) return;
    uint8_t c = s->cls;
    if (s->prev != ZNONE) gSlabs[s->prev].next = s->next;
    else gPartialHead[c] = s->next;
    if (s->next != ZNONE) gSlabs[s->next].prev = s->prev;
    s->prev = s->next = ZNONE;
    s->in_partial = 0u;
}

/* Allocate a slot for comp_len bytes (1..ZMAX_COMP_BYTES) and copy data into it.
 * Caller holds gZpLock. Returns encoded handle or 0 on failure. */
static uint32_t zslab_store(const uint8_t *data, uint32_t comp_len)
{
    uint8_t c = zcls_for_len(comp_len);
    if (c >= ZCLS_COUNT) return 0u;

    uint16_t si = gPartialHead[c];
    if (si == ZNONE) {
        if (gFreeSlabHead == ZNONE)
            return 0u;

        vm_page_t m = VM_PAGE_NULL;
        uint8_t *ext_va = NULL;
        if (gExtFreeCount > 0u) {
            /* Prefer zero-cost external DRAM slabs outside XNU's 62 MiB managed RAM! */
            ext_va = gExtPool[--gExtFreeCount];
        } else {
            /* Grab a fresh 4 KiB physical page directly (deadlock-free, no kernel_map!) */
            if ((gZpStats.slab_pages - gZpStats.ext_slab_pages) >= gZpMaxSlabs)
                return 0u;
            /* Keep a tiny free-page floor so grabbing 1 slab never starves VM interrupts */
            if (vm_page_free_count <= vm_page_free_reserved + 8u)
                return 0u;
            m = vm_page_grab();
            if (m == VM_PAGE_NULL)
                return 0u;
        }

        si = gFreeSlabHead;
        gFreeSlabHead = gSlabs[si].next;

        struct zslab *s = &gSlabs[si];
        s->page = m;
        s->ext_va = ext_va;
        s->cls = c;
        s->used = 0u;
        s->in_partial = 0u;
        s->prev = s->next = ZNONE;
        uint8_t cap = kClsCap[c];
        s->free_mask = (cap >= 32u) ? 0xffffffffu : ((1u << cap) - 1u);
        gZpStats.slab_pages++;
        if (ext_va)
            gZpStats.ext_slab_pages++;
        zslab_partial_push(si);
    }

    struct zslab *s = &gSlabs[si];
    uint32_t slot = (uint32_t)__builtin_ctz(s->free_mask);
    s->free_mask &= ~(1u << slot);
    s->used++;
    if (s->free_mask == 0u)
        zslab_partial_remove(si);

    uint8_t *base = s->ext_va ? s->ext_va : (uint8_t *)phys_to_virt((pmap_paddr_t)s->page->phys_page << PAGE_SHIFT);
    memcpy(base + slot * (uint32_t)kClsStride[c], data, comp_len);

    gZpStats.comp_pages++;
    gZpStats.comp_bytes += comp_len;

    /* Encode: bits[31:16]=slab_idx(12b), bits[15:11]=slot(5b), bits[10:0]=comp_len(0 means RAW 4096B) */
    uint32_t enc_len = (comp_len == 4096u) ? 0u : (comp_len & 0x7ffu);
    return (1u << 28) | (((uint32_t)si & 0xfffu) << 16) | ((slot & 0x1fu) << 11) | enc_len;
}

/* Free a previously stored handle. Returns vm_page_t to release OUTSIDE gZpLock if slab emptied. */
static vm_page_t zslab_free_handle(uint32_t handle)
{
    if (handle == 0u) return VM_PAGE_NULL;
    if (handle == ZHANDLE_ZERO) {
        if (gZpStats.zero_pages > 0u) gZpStats.zero_pages--;
        return VM_PAGE_NULL;
    }

    uint16_t si = (uint16_t)((handle >> 16) & 0xfffu);
    uint32_t slot = (handle >> 11) & 0x1fu;
    uint32_t enc_len = handle & 0x7ffu;
    uint32_t comp_len = (enc_len == 0u) ? 4096u : enc_len;

    struct zslab *s = &gSlabs[si];
    s->free_mask |= (1u << slot);
    if (s->used > 0u) s->used--;
    if (gZpStats.comp_pages > 0u) gZpStats.comp_pages--;
    if (gZpStats.comp_bytes >= comp_len) gZpStats.comp_bytes -= comp_len;
    else gZpStats.comp_bytes = 0u;

    if (s->used == 0u) {
        zslab_partial_remove(si);
        vm_page_t m = s->page;
        uint8_t *ext_va = s->ext_va;
        s->page = VM_PAGE_NULL;
        s->ext_va = NULL;
        s->free_mask = 0u;
        s->next = gFreeSlabHead;
        gFreeSlabHead = si;
        if (gZpStats.slab_pages > 0u) gZpStats.slab_pages--;
        if (ext_va) {
            if (gZpStats.ext_slab_pages > 0u) gZpStats.ext_slab_pages--;
            if (gExtFreeCount < ZEXT_POOL_MAX)
                gExtPool[gExtFreeCount++] = ext_va;
            return VM_PAGE_NULL;
        }
        return m;
    } else if (!s->in_partial) {
        zslab_partial_push(si);
    }
    return VM_PAGE_NULL;
}

static uint16_t zentry_find(uint32_t obj_id, uint32_t page_idx, uint16_t *prev_hash_out)
{
    uint32_t b = zhash_idx(obj_id, page_idx);
    uint16_t prev = ZNONE;
    uint16_t cur = gBuckets[b];
    while (cur != ZNONE) {
        if (gEntries[cur].obj_id == obj_id && gEntries[cur].page_idx == page_idx) {
            if (prev_hash_out) *prev_hash_out = prev;
            return cur;
        }
        prev = cur;
        cur = gEntries[cur].hash_next;
    }
    return ZNONE;
}

static void zentry_unlink_and_free(n31_zobj_t zp, uint16_t ei, uint16_t prev_hash)
{
    struct zentry *e = &gEntries[ei];
    uint32_t b = zhash_idx(e->obj_id, e->page_idx);
    if (prev_hash != ZNONE) gEntries[prev_hash].hash_next = e->hash_next;
    else gBuckets[b] = e->hash_next;

    if (e->obj_prev != ZNONE) gEntries[e->obj_prev].obj_next = e->obj_next;
    else if (zp) zp->head_entry = e->obj_next;
    if (e->obj_next != ZNONE) gEntries[e->obj_next].obj_prev = e->obj_prev;

    e->obj_id = 0u;
    e->handle = 0u;
    e->hash_next = gFreeEntryHead;
    gFreeEntryHead = ei;
    if (gZpStats.stored_pages > 0u) gZpStats.stored_pages--;
}

/* ============================================================================
 * 3. XNU memory_object_pager_ops_t Implementation
 * ============================================================================ */

static void n31_zpager_reference(memory_object_t mem_obj);
static void n31_zpager_deallocate(memory_object_t mem_obj);
static kern_return_t n31_zpager_mo_init(memory_object_t mem_obj,
                                        memory_object_control_t control,
                                        memory_object_cluster_size_t pg_size);
static kern_return_t n31_zpager_terminate(memory_object_t mem_obj);
static kern_return_t n31_zpager_data_request(memory_object_t mem_obj,
                                             memory_object_offset_t offset,
                                             memory_object_cluster_size_t length,
                                             vm_prot_t protection_required,
                                             memory_object_fault_info_t fault_info);
static kern_return_t n31_zpager_data_return(memory_object_t mem_obj,
                                            memory_object_offset_t offset,
                                            memory_object_cluster_size_t size,
                                            memory_object_offset_t *resid_offset,
                                            int *io_error,
                                            boolean_t dirty,
                                            boolean_t kernel_copy,
                                            int upl_flags);
static kern_return_t n31_zpager_data_initialize(memory_object_t mem_obj,
                                                memory_object_offset_t offset,
                                                memory_object_cluster_size_t size);
static kern_return_t n31_zpager_data_unlock(memory_object_t mem_obj,
                                            memory_object_offset_t offset,
                                            memory_object_size_t size,
                                            vm_prot_t desired_access);
static kern_return_t n31_zpager_synchronize(memory_object_t mem_obj,
                                            memory_object_offset_t offset,
                                            memory_object_size_t length,
                                            vm_sync_t sync_flags);
static kern_return_t n31_zpager_map(memory_object_t mem_obj, vm_prot_t prot);
static kern_return_t n31_zpager_last_unmap(memory_object_t mem_obj);

static const struct memory_object_pager_ops n31_zpager_ops = {
    n31_zpager_reference,
    n31_zpager_deallocate,
    n31_zpager_mo_init,
    n31_zpager_terminate,
    n31_zpager_data_request,
    n31_zpager_data_return,
    n31_zpager_data_initialize,
    n31_zpager_data_unlock,
    n31_zpager_synchronize,
    n31_zpager_map,
    n31_zpager_last_unmap,
    NULL,
    "n31_zpager"
};

static inline n31_zobj_t mo_to_zobj(memory_object_t mo)
{
    return (n31_zobj_t)mo;
}

static void n31_zpager_reference(memory_object_t mem_obj)
{
    n31_zobj_t zp = mo_to_zobj(mem_obj);
    if (!zp) return;
    lck_mtx_lock(&gZpLock);
    zp->ref_count++;
    lck_mtx_unlock(&gZpLock);
}

static void n31_zpager_deallocate(memory_object_t mem_obj)
{
    n31_zobj_t zp = mo_to_zobj(mem_obj);
    if (!zp) return;
    lck_mtx_lock(&gZpLock);
    if (--zp->ref_count > 0u) {
        lck_mtx_unlock(&gZpLock);
        return;
    }
    /* Release any leftover entries (defensive) */
    vm_page_t free_pages[16];
    uint32_t nfree = 0u;
    while (zp->head_entry != ZNONE) {
        uint16_t ei = zp->head_entry;
        uint16_t prev_hash = ZNONE;
        uint16_t found = zentry_find(zp->obj_id, gEntries[ei].page_idx, &prev_hash);
        uint32_t handle = gEntries[ei].handle;
        if (found == ei)
            zentry_unlink_and_free(zp, ei, prev_hash);
        else
            zp->head_entry = gEntries[ei].obj_next;
        vm_page_t m = zslab_free_handle(handle);
        if (m != VM_PAGE_NULL) {
            if (nfree < 16u) free_pages[nfree++] = m;
            else {
                lck_mtx_unlock(&gZpLock);
                vm_page_release(m);
                lck_mtx_lock(&gZpLock);
            }
        }
    }
    if (gZpStats.active_objs > 0u) gZpStats.active_objs--;
    lck_mtx_unlock(&gZpLock);

    for (uint32_t i = 0; i < nfree; i++)
        vm_page_release(free_pages[i]);
    kfree(zp, sizeof(*zp));
}

static kern_return_t n31_zpager_mo_init(memory_object_t mem_obj,
                                        memory_object_control_t control,
                                        memory_object_cluster_size_t pg_size)
{
    (void)pg_size;
    n31_zobj_t zp = mo_to_zobj(mem_obj);
    if (!zp || control == MEMORY_OBJECT_CONTROL_NULL)
        return KERN_INVALID_ARGUMENT;

    memory_object_control_reference(control);
    lck_mtx_lock(&gZpLock);
    zp->control = control;
    zp->terminated = 0u;
    lck_mtx_unlock(&gZpLock);

    return KERN_SUCCESS;
}

static kern_return_t n31_zpager_terminate(memory_object_t mem_obj)
{
    n31_zobj_t zp = mo_to_zobj(mem_obj);
    if (!zp) return KERN_INVALID_ARGUMENT;

    memory_object_control_t control;
    vm_page_t free_pages[32];
    uint32_t nfree = 0u;

    lck_mtx_lock(&gZpLock);
    control = zp->control;
    zp->control = MEMORY_OBJECT_CONTROL_NULL;
    zp->terminated = 1u;

    /* Immediately reclaim all compressed chunks & slab pages belonging to this object! */
    while (zp->head_entry != ZNONE) {
        uint16_t ei = zp->head_entry;
        uint16_t prev_hash = ZNONE;
        uint16_t found = zentry_find(zp->obj_id, gEntries[ei].page_idx, &prev_hash);
        uint32_t handle = gEntries[ei].handle;
        if (found == ei)
            zentry_unlink_and_free(zp, ei, prev_hash);
        else
            zp->head_entry = gEntries[ei].obj_next;
        vm_page_t m = zslab_free_handle(handle);
        if (m != VM_PAGE_NULL) {
            if (nfree < 32u) {
                free_pages[nfree++] = m;
            } else {
                lck_mtx_unlock(&gZpLock);
                for (uint32_t i = 0; i < nfree; i++)
                    vm_page_release(free_pages[i]);
                nfree = 0u;
                vm_page_release(m);
                lck_mtx_lock(&gZpLock);
            }
        }
    }
    lck_mtx_unlock(&gZpLock);

    for (uint32_t i = 0; i < nfree; i++)
        vm_page_release(free_pages[i]);

    if (control != MEMORY_OBJECT_CONTROL_NULL)
        memory_object_control_deallocate(control);
    return KERN_SUCCESS;
}

static kern_return_t n31_zpager_data_request(memory_object_t mem_obj,
                                             memory_object_offset_t offset,
                                             memory_object_cluster_size_t length,
                                             vm_prot_t protection_required,
                                             memory_object_fault_info_t fault_info)
{
    (void)protection_required;
    (void)fault_info;
    n31_zobj_t zp = mo_to_zobj(mem_obj);
    if (!zp) return KERN_FAILURE;

    uint32_t page_idx = (uint32_t)(offset >> PAGE_SHIFT);

    /* length == 0: VM existence probe (used by vm_object_collapse / COW) */
    if (length == 0u) {
        lck_mtx_lock(&gZpLock);
        uint16_t ei = zentry_find(zp->obj_id, page_idx, NULL);
        lck_mtx_unlock(&gZpLock);
        return (ei != ZNONE) ? KERN_SUCCESS : KERN_FAILURE;
    }

    memory_object_control_t control;
    boolean_t has_page = FALSE;
    vm_page_t rel_page = VM_PAGE_NULL;

    lck_mtx_lock(&gZpLock);
    control = zp->control;
    uint16_t prev_hash = ZNONE;
    uint16_t ei = zentry_find(zp->obj_id, page_idx, &prev_hash);
    if (ei != ZNONE) {
        has_page = TRUE;
    }
    lck_mtx_unlock(&gZpLock);

    if (control == MEMORY_OBJECT_CONTROL_NULL)
        return KERN_FAILURE;

    /* Only return UPL_ABORT_UNAVAILABLE when the pager truly never stored this page
     * (so vm_fault can search object->shadow). Stored ZHANDLE_ZERO pages MUST be
     * explicitly zero-filled and committed below so they shadow any non-zero parent! */
    if (!has_page) {
        upl_t upl = UPL_NULL;
        unsigned int pl_cnt = 0;
        kern_return_t kr = memory_object_super_upl_request(
            control, offset, PAGE_SIZE, PAGE_SIZE,
            &upl, NULL, &pl_cnt,
            UPL_NO_SYNC | UPL_RET_ONLY_ABSENT | UPL_SET_LITE | UPL_SET_INTERNAL);
        if (kr == KERN_SUCCESS && upl != UPL_NULL) {
            upl_range_needed(upl, 0, 1);
            upl_abort(upl, UPL_ABORT_UNAVAILABLE);
            upl_deallocate(upl);
        }
        return KERN_SUCCESS;
    }

    /* Request 1-page UPL marked dirty so we can immediately free the compressed slot! */
    upl_t upl = UPL_NULL;
    unsigned int pl_cnt = 0;
    kern_return_t kr = memory_object_super_upl_request(
        control, offset, PAGE_SIZE, PAGE_SIZE,
        &upl, NULL, &pl_cnt,
        UPL_NO_SYNC | UPL_RET_ONLY_ABSENT | UPL_SET_LITE | UPL_SET_INTERNAL | UPL_REQUEST_SET_DIRTY);
    if (kr != KERN_SUCCESS || upl == UPL_NULL)
        return KERN_SUCCESS;

    upl_range_needed(upl, 0, 1);
    upl_page_info_t *pl = UPL_GET_INTERNAL_PAGE_LIST(upl);
    if (!UPL_PAGE_PRESENT(pl, 0)) {
        upl_abort(upl, 0);
        upl_deallocate(upl);
        return KERN_SUCCESS;
    }

    ppnum_t pnum = upl_phys_page(pl, 0);
    uint8_t *dst = (uint8_t *)phys_to_virt((pmap_paddr_t)pnum << PAGE_SHIFT);

    int decomp_rc = -2;
    rel_page = VM_PAGE_NULL;

    lck_mtx_lock(&gZpLock);
    prev_hash = ZNONE;
    ei = zentry_find(zp->obj_id, page_idx, &prev_hash);
    if (ei == ZNONE) {
        decomp_rc = 0; /* vanished concurrently -> unavailable (zero-fill) */
    } else {
        uint32_t handle = gEntries[ei].handle;
        if (handle == ZHANDLE_ZERO) {
            bzero(dst, PAGE_SIZE);
            decomp_rc = 4096;
        } else {
            uint16_t si = (uint16_t)((handle >> 16) & 0xfffu);
            uint32_t slot = (handle >> 11) & 0x1fu;
            uint32_t enc_len = handle & 0x7ffu;
            struct zslab *s = &gSlabs[si];
            const uint8_t *cbase = s->ext_va
                ? s->ext_va
                : (const uint8_t *)phys_to_virt((pmap_paddr_t)s->page->phys_page << PAGE_SHIFT);
            const uint8_t *csrc = cbase + slot * (uint32_t)kClsStride[s->cls];
            if (enc_len == 0u) {
                memcpy(dst, csrc, 4096u);
                decomp_rc = 4096;
            } else {
                decomp_rc = n31_lz4_decompress_4k(csrc, enc_len, dst);
            }
        }
        zentry_unlink_and_free(zp, ei, prev_hash);
        rel_page = zslab_free_handle(handle);
        if (decomp_rc == 4096)
            gZpStats.pageins++;
    }
    lck_mtx_unlock(&gZpLock);

    if (rel_page != VM_PAGE_NULL)
        vm_page_release(rel_page);

    if (decomp_rc == 4096) {
        upl_commit(upl, NULL, 0);
    } else if (decomp_rc == 0) {
        upl_abort(upl, UPL_ABORT_UNAVAILABLE);
    } else {
        kprintf("N31ZP: decompress error obj=%u pg=%u rc=%d\n", zp->obj_id, page_idx, decomp_rc);
        upl_abort(upl, UPL_ABORT_ERROR);
    }
    upl_deallocate(upl);
    return KERN_SUCCESS;
}

static kern_return_t n31_zpager_store_upl(n31_zobj_t zp,
                                          memory_object_offset_t offset,
                                          memory_object_cluster_size_t size,
                                          boolean_t only_if_absent,
                                          boolean_t must_accept)
{
    if (!zp) return KERN_SUCCESS;

    lck_mtx_lock(&gZpLock);
    memory_object_control_t control = zp->control;
    boolean_t term = zp->terminated;
    lck_mtx_unlock(&gZpLock);

    if (term || control == MEMORY_OBJECT_CONTROL_NULL)
        return KERN_SUCCESS;

    upl_t upl = UPL_NULL;
    unsigned int pl_cnt = 0;
    int req_flags = UPL_NOBLOCK | UPL_CLEAN_IN_PLACE |
                    UPL_RET_ONLY_DIRTY | UPL_COPYOUT_FROM |
                    UPL_NO_SYNC | UPL_SET_INTERNAL | UPL_SET_LITE | UPL_FOR_PAGEOUT;

    kern_return_t kr = memory_object_super_upl_request(
        control, offset, size, size,
        &upl, NULL, &pl_cnt, req_flags);
    if (kr != KERN_SUCCESS || upl == UPL_NULL)
        return KERN_SUCCESS;

    upl_page_info_t *pl = UPL_GET_INTERNAL_PAGE_LIST(upl);
    uint32_t npages = (uint32_t)(upl->size / PAGE_SIZE);
    uint32_t base_pg = (uint32_t)(upl->offset >> PAGE_SHIFT);
    boolean_t any_present = FALSE;

    for (uint32_t i = 0; i < npages; i++) {
        boolean_t empty = FALSE;
        if (!UPL_PAGE_PRESENT(pl, i))
            continue;
        any_present = TRUE;
        if (!UPL_DIRTY_PAGE(pl, i) && !UPL_PRECIOUS_PAGE(pl, i)) {
            upl_abort_range(upl, i * PAGE_SIZE, PAGE_SIZE, UPL_ABORT_FREE_ON_EMPTY, &empty);
            continue;
        }

        ppnum_t pnum = upl_phys_page(pl, i);
        const uint8_t *src = (const uint8_t *)phys_to_virt((pmap_paddr_t)pnum << PAGE_SHIFT);
        uint32_t page_idx = base_pg + i;
        boolean_t stored = FALSE;
        boolean_t redirtied = FALSE;
        vm_page_t rel_page = VM_PAGE_NULL;

        lck_mtx_lock(&gZpLock);
        if (!zp->terminated) {
            uint16_t prev_hash = ZNONE;
            uint16_t existing = zentry_find(zp->obj_id, page_idx, &prev_hash);
            if (only_if_absent && existing != ZNONE) {
                stored = TRUE;
            } else if (existing != ZNONE || gFreeEntryHead != ZNONE) {
                uint32_t new_handle = 0u;
                if (n31_page_is_zero(src)) {
                    new_handle = ZHANDLE_ZERO;
                    gZpStats.zero_pages++;
                } else {
                    uint32_t clen = n31_lz4_compress_4k(src, gCompTmp, ZMAX_COMP_BYTES);
                    if (clen > 0u) {
                        new_handle = zslab_store(gCompTmp, clen);
                    } else if (must_accept) {
                        /* data_initialize / UPL_MSYNC MUST accept incompressible pages cleanly */
                        new_handle = zslab_store(src, 4096u);
                    }
                }

                /* If a user write fault re-dirtied this UPL_CLEAN_IN_PLACE page while
                 * we were compressing it, discard our potentially torn compressed copy
                 * AND any stale prior slot, and commit with UPL_COMMIT_SET_DIRTY so
                 * vm_pageout never moves the modified page onto the clean queue! */
                if (!only_if_absent && pmap_is_modified(pnum)) {
                    redirtied = TRUE;
                    if (new_handle != 0u) {
                        vm_page_t m_new = zslab_free_handle(new_handle);
                        if (m_new != VM_PAGE_NULL) {
                            lck_mtx_unlock(&gZpLock);
                            vm_page_release(m_new);
                            lck_mtx_lock(&gZpLock);
                        }
                        new_handle = 0u;
                    }
                    prev_hash = ZNONE;
                    existing = zentry_find(zp->obj_id, page_idx, &prev_hash);
                    if (existing != ZNONE) {
                        uint32_t old_h = gEntries[existing].handle;
                        zentry_unlink_and_free(zp, existing, prev_hash);
                        rel_page = zslab_free_handle(old_h);
                    }
                } else if (new_handle != 0u) {
                    if (existing != ZNONE) {
                        rel_page = zslab_free_handle(gEntries[existing].handle);
                        gEntries[existing].handle = new_handle;
                    } else {
                        uint16_t ei = gFreeEntryHead;
                        gFreeEntryHead = gEntries[ei].hash_next;
                        struct zentry *e = &gEntries[ei];
                        e->obj_id = zp->obj_id;
                        e->page_idx = page_idx;
                        e->handle = new_handle;

                        uint32_t b = zhash_idx(zp->obj_id, page_idx);
                        e->hash_next = gBuckets[b];
                        gBuckets[b] = ei;

                        e->obj_prev = ZNONE;
                        e->obj_next = zp->head_entry;
                        if (zp->head_entry != ZNONE)
                            gEntries[zp->head_entry].obj_prev = ei;
                        zp->head_entry = ei;
                        gZpStats.stored_pages++;
                    }
                    gZpStats.pageouts++;
                    stored = TRUE;
                } else {
                    gZpStats.incomp_skips++;
                }
            } else {
                gZpStats.incomp_skips++;
            }
        }
        lck_mtx_unlock(&gZpLock);

        if (rel_page != VM_PAGE_NULL)
            vm_page_release(rel_page);

        if (redirtied) {
            upl_commit_range(upl, i * PAGE_SIZE, PAGE_SIZE,
                             UPL_COMMIT_SET_DIRTY | UPL_COMMIT_FREE_ON_EMPTY, pl, npages, &empty);
        } else if (stored) {
            upl_commit_range(upl, i * PAGE_SIZE, PAGE_SIZE,
                             UPL_COMMIT_FREE_ON_EMPTY, pl, npages, &empty);
        } else {
            /* Mark referenced so vm_pageout_scan moves incompressible page out of inactive head */
            upl_abort_range(upl, i * PAGE_SIZE, PAGE_SIZE,
                            UPL_ABORT_REFERENCE | UPL_ABORT_FREE_ON_EMPTY, &empty);
        }
    }

    if (!any_present)
        upl_abort(upl, 0);

    upl_deallocate(upl);
    return KERN_SUCCESS;
}

static kern_return_t n31_zpager_data_return(memory_object_t mem_obj,
                                            memory_object_offset_t offset,
                                            memory_object_cluster_size_t size,
                                            memory_object_offset_t *resid_offset,
                                            int *io_error,
                                            boolean_t dirty,
                                            boolean_t kernel_copy,
                                            int upl_flags)
{
    (void)resid_offset;
    (void)io_error;
    (void)dirty;
    (void)kernel_copy;
    boolean_t must_accept = ((upl_flags & (UPL_MSYNC | UPL_IOSYNC)) != 0) ? TRUE : FALSE;
    return n31_zpager_store_upl(mo_to_zobj(mem_obj), offset, size, FALSE, must_accept);
}

static kern_return_t n31_zpager_data_initialize(memory_object_t mem_obj,
                                                memory_object_offset_t offset,
                                                memory_object_cluster_size_t size)
{
    return n31_zpager_store_upl(mo_to_zobj(mem_obj), offset, size, TRUE, TRUE);
}

static kern_return_t n31_zpager_data_unlock(memory_object_t mem_obj,
                                            memory_object_offset_t offset,
                                            memory_object_size_t size,
                                            vm_prot_t desired_access)
{
    (void)mem_obj; (void)offset; (void)size; (void)desired_access;
    return KERN_FAILURE;
}

static kern_return_t n31_zpager_synchronize(memory_object_t mem_obj,
                                            memory_object_offset_t offset,
                                            memory_object_size_t length,
                                            vm_sync_t sync_flags)
{
    (void)sync_flags;
    n31_zobj_t zp = mo_to_zobj(mem_obj);
    if (zp && zp->control != MEMORY_OBJECT_CONTROL_NULL)
        memory_object_synchronize_completed(zp->control, offset, length);
    return KERN_SUCCESS;
}

static kern_return_t n31_zpager_map(memory_object_t mem_obj, vm_prot_t prot)
{
    (void)mem_obj; (void)prot;
    return KERN_SUCCESS;
}

static kern_return_t n31_zpager_last_unmap(memory_object_t mem_obj)
{
    (void)mem_obj;
    return KERN_SUCCESS;
}

/* ============================================================================
 * 4. Public Entry Points & Boot Self-Test
 * ============================================================================ */

boolean_t n31_zpager_is_default(memory_object_default_t dmm)
{
    return (gZpEnabled && dmm != MEMORY_OBJECT_DEFAULT_NULL && dmm == gZpDmmPort) ? TRUE : FALSE;
}

kern_return_t n31_zpager_object_create(vm_size_t new_size,
                                       memory_object_t *new_mem_obj)
{
    (void)new_size;
    if (!gZpEnabled || !new_mem_obj)
        return KERN_RESOURCE_SHORTAGE;

    n31_zobj_t zp = (n31_zobj_t)kalloc(sizeof(*zp));
    if (!zp)
        return KERN_RESOURCE_SHORTAGE;
    bzero(zp, sizeof(*zp));

    zp->pager_header.io_bits = IKOT_MEMORY_OBJECT;
    zp->pager_ops = &n31_zpager_ops;
    zp->control = MEMORY_OBJECT_CONTROL_NULL;
    zp->ref_count = 1u;
    zp->head_entry = ZNONE;

    lck_mtx_lock(&gZpLock);
    zp->obj_id = gZpNextObjId++;
    if (gZpNextObjId == 0u) gZpNextObjId = 1u;
    gZpStats.active_objs++;
    lck_mtx_unlock(&gZpLock);

    *new_mem_obj = (memory_object_t)zp;
    return KERN_SUCCESS;
}

void n31_zpager_get_stats(struct n31_zpager_stats *out)
{
    if (!out) return;
    if (!gZpEnabled) {
        bzero(out, sizeof(*out));
        return;
    }
    *out = gZpStats;
}

boolean_t n31_zpager_can_compress(void)
{
    if (!gZpEnabled)
        return FALSE;
    if (gExtFreeCount == 0u &&
        (gZpStats.slab_pages - gZpStats.ext_slab_pages) + 8u >= gZpMaxSlabs)
        return FALSE;
    if (gZpStats.slab_pages + 8u >= ZSLAB_MAX)
        return FALSE;
    if (gZpStats.stored_pages + 64u >= ZENTRY_MAX)
        return FALSE;
    return TRUE;
}

static boolean_t n31_lz4_selftest(void)
{
    uint8_t *in = (uint8_t *)kalloc(4096u);
    uint8_t *out = (uint8_t *)kalloc(4096u);
    uint8_t *cmp = (uint8_t *)kalloc(2048u);
    if (!in || !out || !cmp) {
        if (in) kfree(in, 4096u);
        if (out) kfree(out, 4096u);
        if (cmp) kfree(cmp, 2048u);
        return FALSE;
    }

    boolean_t ok = TRUE;
    /* Pattern 1: Structured ARM heap-like pointers + zeros */
    for (uint32_t i = 0; i < 4096u; i += 4u) {
        uint32_t v = (i & 16u) ? (0x1c000000u + (i & 0x3fc)) : 0u;
        in[i] = (uint8_t)v; in[i+1] = (uint8_t)(v >> 8);
        in[i+2] = (uint8_t)(v >> 16); in[i+3] = (uint8_t)(v >> 24);
    }
    uint32_t clen = n31_lz4_compress_4k(in, cmp, ZMAX_COMP_BYTES);
    int dlen = (clen > 0u) ? n31_lz4_decompress_4k(cmp, clen, out) : -1;
    if (dlen != 4096) ok = FALSE;
    for (uint32_t i = 0; ok && i < 4096u; i++) {
        if (in[i] != out[i]) ok = FALSE;
    }

    /* Pattern 2: Repeating ASCII strings + binary */
    for (uint32_t i = 0; i < 4096u; i++) {
        in[i] = (uint8_t)((i < 2048u) ? ("com.apple.SpringBoard.plist\0"[i % 28u]) : ((i * 37u) & 0x3fu));
    }
    uint32_t clen2 = n31_lz4_compress_4k(in, cmp, ZMAX_COMP_BYTES);
    int dlen2 = (clen2 > 0u) ? n31_lz4_decompress_4k(cmp, clen2, out) : -1;
    if (dlen2 != 4096) ok = FALSE;
    for (uint32_t i = 0; ok && i < 4096u; i++) {
        if (in[i] != out[i]) ok = FALSE;
    }

    kfree(in, 4096u);
    kfree(out, 4096u);
    kfree(cmp, 2048u);
    if (ok) {
        kprintf("N31ZP: LZ4 self-test PASS (heap=%uB/4096B, plist=%uB/4096B)\n", clen, clen2);
    } else {
        kprintf("N31ZP: LZ4 self-test FAILED!\n");
    }
    return ok;
}

void n31_zpager_init(void)
{
    uint32_t zram_en = 1u;
    PE_parse_boot_argn("n31_zram", &zram_en, sizeof(zram_en));
    if (!zram_en) {
        kprintf("N31ZP: disabled by boot-arg n31_zram=0\n");
        return;
    }

    uint32_t max_mb = 12u;
    if (PE_parse_boot_argn("n31_zram_mb", &max_mb, sizeof(max_mb))) {
        if (max_mb < 2u) max_mb = 2u;
        if (max_mb > 12u) max_mb = 12u;
    }
    gZpMaxSlabs = max_mb * 256u;

    if (!n31_lz4_selftest())
        return;

    gZpLckGrp = lck_grp_alloc_init("n31_zpager", LCK_GRP_ATTR_NULL);
    lck_mtx_init(&gZpLock, gZpLckGrp, LCK_ATTR_NULL);

    gSlabs   = (struct zslab *)kalloc(ZSLAB_MAX * sizeof(struct zslab));
    gEntries = (struct zentry *)kalloc(ZENTRY_MAX * sizeof(struct zentry));
    gBuckets = (uint16_t *)kalloc(ZHASH_BUCKETS * sizeof(uint16_t));
    if (!gSlabs || !gEntries || !gBuckets) {
        kprintf("N31ZP: metadata alloc failed\n");
        return;
    }
    bzero(gSlabs, ZSLAB_MAX * sizeof(struct zslab));
    bzero(gEntries, ZENTRY_MAX * sizeof(struct zentry));
    memset(gBuckets, 0xff, ZHASH_BUCKETS * sizeof(uint16_t));

    for (uint32_t c = 0; c < ZCLS_COUNT; c++)
        gPartialHead[c] = ZNONE;

    for (uint32_t i = 0; i < ZSLAB_MAX; i++)
        gSlabs[i].next = (i + 1u < ZSLAB_MAX) ? (uint16_t)(i + 1u) : ZNONE;
    gFreeSlabHead = 0u;

    for (uint32_t i = 0; i < ZENTRY_MAX; i++)
        gEntries[i].hash_next = (i + 1u < ZENTRY_MAX) ? (uint16_t)(i + 1u) : ZNONE;
    gFreeEntryHead = 0u;

    gZpDmmPort = ipc_port_alloc_kernel();
    if (gZpDmmPort == IPC_PORT_NULL) {
        kprintf("N31ZP: ipc_port_alloc_kernel failed\n");
        return;
    }
    /* Keep an extra send right so the default memory manager port stays alive forever */
    ipc_port_make_send(gZpDmmPort);

    bzero(&gZpStats, sizeof(gZpStats));

    /* Reclaim unused top-of-DRAM windows outside XNU's 62 MiB managed memory as
     * write-back cached zero-cost compression slabs (+1,360 KiB = 340 free pages!). */
    static const struct { uint32_t pa; uint32_t bytes; } kExtWins[] = {
        { 0x0be68000u, 0x00098000u }, /* 608 KiB: dead ios4boot scratch + consumed NAND manifest */
        { 0x0bf40000u, 0x00080000u }, /* 512 KiB: top-of-DRAM below N31_NAND_DMA_PHYS (0x0bfc0000) */
        { 0x0bfc4000u, 0x0003c000u }, /* 240 KiB: top-of-DRAM above N31_NAND_DMA_PHYS + 16 KiB */
    };
    gExtFreeCount = 0u;
    gExtTotalCount = 0u;
    for (uint32_t w = 0; w < 3u; w++) {
        vm_offset_t va = io_map_spec(kExtWins[w].pa, kExtWins[w].bytes, VM_WIMG_COPYBACK);
        if (va) {
            uint32_t npg = kExtWins[w].bytes >> PAGE_SHIFT;
            for (uint32_t p = 0; p < npg && gExtFreeCount < ZEXT_POOL_MAX; p++) {
                gExtPool[gExtFreeCount++] = (uint8_t *)(va + (p << PAGE_SHIFT));
                gExtTotalCount++;
            }
        }
    }

    gZpStats.enabled = 1u;
    gZpEnabled = TRUE;

    /* Tell vm_fault.c NEED_TO_HARD_THROTTLE_THIS_TASK() that swap space is plentiful! */
    extern unsigned int dp_pages_free;
    dp_pages_free = ZENTRY_MAX;

    memory_object_default_t dmm = gZpDmmPort;
    kern_return_t kr = host_default_memory_manager(host_priv_self(), &dmm, PAGE_SIZE);
    if (kr != KERN_SUCCESS) {
        kprintf("N31ZP: host_default_memory_manager failed kr=%d\n", kr);
        gZpEnabled = FALSE;
        gZpStats.enabled = 0u;
        return;
    }

    kprintf("N31ZP: IN-RAM LZ4 VM COMPRESSOR ONLINE (cap=%u MiB + %u KiB ext slabs, max=%u virt pages, meta=%u KiB)\n",
            max_mb, gExtTotalCount * 4u, ZENTRY_MAX,
            (uint32_t)((ZSLAB_MAX * sizeof(struct zslab) +
                        ZENTRY_MAX * sizeof(struct zentry) +
                        ZHASH_BUCKETS * sizeof(uint16_t)) / 1024u));
}
