/* nanort entry: banner, memory report, then the app (app_main). */
#include "nanort.h"

extern char __image_end[], __heap_start[];
void app_main(void);

void nanort_exception(uint32_t kind, uint32_t lr)
{
    static const char *names[] = { "reset", "undefined", "swi", "prefetch abort", "data abort", "?", "irq", "fiq" };
    uint32_t dfar, dfsr;
    __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(dfar));
    __asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(dfsr));
    nr_printf("[nanort] EXCEPTION %s lr=%08x dfar=%08x dfsr=%08x\n", names[kind & 7], lr, dfar, dfsr);
}

void nanort_main(uint32_t boot_args)
{
    nr_printf("[nanort] started, boot_args=%08x image_end=%08x heap_start=%08x\n",
              boot_args, (uint32_t)(uintptr_t)__image_end, (uint32_t)(uintptr_t)__heap_start);
    nr_printf("[nanort] heap free %u KiB, largest block %u KiB\n",
              nr_heap_free() / 1024u, nr_heap_largest() / 1024u);
    nr_printf("[nanort] touch init %d\n", nr_touch_init());
    app_main();
    nr_puts("[nanort] app returned\n");
}
