#ifndef NANORT_HB_HEAP_H
#define NANORT_HB_HEAP_H
#include <stdint.h>
uint32_t hb_os_heap_free(void);
uint32_t hb_os_heap_largest(void);
void *hb_os_alloc(uint32_t size);
void hb_os_free(void *p);
/* One app-owned block the NanoApps resident frees on unload; here it is just
 * a variable, since nanort runs one app until power off. */
extern void *nanort_hb_aux_block;
#define HB_APP_AUX_BLOCK nanort_hb_aux_block
#endif
