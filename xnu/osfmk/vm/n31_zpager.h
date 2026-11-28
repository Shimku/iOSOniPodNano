/*
 * n31_zpager.h -- In-RAM LZ4 VM page compressor (default memory manager) for N31 (64 MiB DRAM).
 */
#ifndef _VM_N31_ZPAGER_H_
#define _VM_N31_ZPAGER_H_

#include <mach/kern_return.h>
#include <mach/memory_object_types.h>
#include <mach/vm_types.h>

#ifdef __cplusplus
extern "C" {
#endif

extern void n31_zpager_init(void);
extern boolean_t n31_zpager_is_default(memory_object_default_t dmm);
extern kern_return_t n31_zpager_object_create(vm_size_t new_size,
                                              memory_object_t *new_mem_obj);

struct n31_zpager_stats {
    uint32_t enabled;
    uint32_t stored_pages;    /* total pages currently stored (compressed + zero) */
    uint32_t zero_pages;      /* all-zero pages stored in 0 bytes */
    uint32_t comp_pages;      /* LZ4-compressed pages stored in slabs */
    uint32_t slab_pages;      /* 4 KiB physical pages currently backing slabs */
    uint32_t ext_slab_pages;  /* subset of slab_pages backed by zero-cost external DRAM */
    uint32_t comp_bytes;      /* exact compressed payload bytes stored */
    uint32_t pageouts;        /* cumulative compressed pageouts */
    uint32_t pageins;         /* cumulative decompressed pageins */
    uint32_t incomp_skips;    /* incompressible pages left in RAM */
    uint32_t active_objs;     /* active compressed vm_objects */
};

extern void n31_zpager_get_stats(struct n31_zpager_stats *out);
extern boolean_t n31_zpager_can_compress(void);

#ifdef __cplusplus
}
#endif

#endif /* _VM_N31_ZPAGER_H_ */
