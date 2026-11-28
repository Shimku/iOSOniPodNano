/*
 * n31_mbx_hw.h -- S5L8740 PowerVR MBX Lite hardware driver interface for XNU.
 */
#ifndef N31_MBX_HW_H
#define N31_MBX_HW_H

#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/* MBX MMU virtual address space layout (32 MiB = 8192 x 4 KiB pages) */
#define N31_MBX_TOTAL_PAGES      8192u
#define N31_MBX_PB_PAGES         16u    /* 64 KiB parameter buffer + region array */
#define N31_MBX_AUX_PAGES        4u     /* 16 KiB parameter allocator workspace */
#define N31_MBX_PARAM_DATA_PAGES 128u   /* 128 parameter pool pages */
#define N31_MBX_PARAM_PAGES      (N31_MBX_PARAM_DATA_PAGES + 2u) /* +1 template, +1 guard */
#define N31_MBX_DYN_FIRST_PAGE   160u   /* dynamic surface/mem VA starts at 0x000a0000 */

#define N31_MBX_PB_GPU_VA        (1u << 12)                     /* 0x00001000 */
/* +0x840 TA tile-pointer table needs 4 bytes/tile (1440*4 = 0x1680 for 320x576);
 * place +0x844/+0x608 region records at +0x4004 so they never collide! */
#define N31_MBX_SCENE_OFFSET     0x4004u
#define N31_MBX_SCENE_GPU_VA     (N31_MBX_PB_GPU_VA + N31_MBX_SCENE_OFFSET)
#define N31_MBX_AUX_GPU_VA       ((1u + N31_MBX_PB_PAGES) << 12) /* 0x00011000 */
#define N31_MBX_PARAM_GPU_VA     ((1u + N31_MBX_PB_PAGES + N31_MBX_AUX_PAGES) << 12) /* 0x00015000 */

struct n31_mbx_hw_buffers {
    uint32_t *pt_va;             /* 8 * 1024 uint32_t (32 KiB) */
    uint32_t  pt_pa[8];          /* physical address of each 4 KiB page table */
    uint32_t *pb_va;             /* 64 KiB */
    uint32_t  pb_pa[N31_MBX_PB_PAGES];
    uint32_t *aux_va;            /* 16 KiB */
    uint32_t  aux_pa[N31_MBX_AUX_PAGES];
    uint32_t *param_va;          /* (128+2) * 4 KiB */
    uint32_t  param_pa[N31_MBX_PARAM_PAGES];
};

/* Initialize hardware MMIO, power/clocks, reset, MMU, and parameter allocator.
 * Returns 1 on success, 0 on failure. */
int n31_mbx_hw_init(const struct n31_mbx_hw_buffers *bufs);

/* Allocate/free contiguous GPU virtual page ranges in the MBX MMU.
 * Returns GPU VA (page-aligned, non-zero) on success, 0 on failure. */
uint32_t n31_mbx_mmu_alloc_and_map(const uint32_t *phys_pages, uint32_t npages);
void n31_mbx_mmu_unmap_and_free(uint32_t gpu_va, uint32_t npages);

/* ARMv7 D-cache maintenance helpers for WB-WA coherency with MBX DMA. */
void n31_mbx_dcache_clean(const void *va, size_t len);
void n31_mbx_dcache_inv(void *va, size_t len);
void n31_mbx_dcache_clean_inv(void *va, size_t len);
void n31_mbx_dcache_clean_all(void);
void n31_mbx_dcache_clean_inv_all(void);

/* Execute one MBXGLEngine cmdType=10 3D scene packet (synchronous TA + ISP). */
int n31_mbx_exec_gles_scene(const uint32_t *cc,
                            const uint32_t *ta_words,
                            uint32_t ta_nwords);

/* Async ISP pipelining API:
 *   n31_mbx_kick_gles_scene: waits any prior in-flight ISP, runs TA synchronously
 *     (~0.7 ms), programs & kicks ISP, and returns immediately while ISP renders.
 *   n31_mbx_wait_isp: waits for any in-flight ISP JOB_DONE (no-op if idle). */
int n31_mbx_kick_gles_scene(const uint32_t *cc,
                            const uint32_t *ta_words,
                            uint32_t ta_nwords);
int n31_mbx_wait_isp(void);

/* Flush any in-flight async MBX scene (callable from Display/SharedClient). */
void n31_mbx_flush_inflight(void);

/* Diagnostics counters */
void n31_mbx_hw_get_stats(uint32_t *scenes_ok, uint32_t *scenes_fail, uint32_t *rearms);

#ifdef __cplusplus
}
#endif

#endif /* N31_MBX_HW_H */
