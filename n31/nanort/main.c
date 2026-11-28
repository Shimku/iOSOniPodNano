/* nanort entry: banner, hardware, bundle check, then the app (app_main).
 * Anything that goes wrong ends on a readable error screen (nr_fail) that
 * leads back to the iPod's own software, never on a garbled screen. */
#include "nanort.h"

extern char __image_end[], __heap_start[];
void app_main(void);

#define MIN_HEAP (1u << 20)

static void hex8(char *o, uint32_t v)
{
    for (int i = 7; i >= 0; i--) { o[i] = "0123456789ABCDEF"[v & 15]; v >>= 4; }
    o[8] = 0;
}

void nanort_exception(uint32_t kind, uint32_t lr)
{
    static const char *names[] = { "reset", "undefined instruction", "swi", "prefetch abort",
                                   "data abort", "?", "irq", "fiq" };
    uint32_t dfar, dfsr;
    __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(dfar));
    __asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(dfsr));
    nr_printf("[nanort] EXCEPTION %s lr=%08x dfar=%08x dfsr=%08x\n", names[kind & 7], lr, dfar, dfsr);
    static char l2[48];
    char h[9];
    int k = 0;
    const char *a = "At ";
    while (*a) l2[k++] = *a++;
    hex8(h, lr); for (int i = 0; h[i]; i++) l2[k++] = h[i];
    a = ", address ";
    while (*a) l2[k++] = *a++;
    hex8(h, dfar); for (int i = 0; h[i]; i++) l2[k++] = h[i];
    l2[k] = 0;
    nr_fail("App stopped", names[kind & 7], l2,
            "The app hit a fault and was stopped. Nothing was saved or changed on the iPod.");
}

void nanort_main(uint32_t boot_args)
{
    nr_printf("[nanort] started, boot_args=%08x image_end=%08x heap_start=%08x\n",
              boot_args, (uint32_t)(uintptr_t)__image_end, (uint32_t)(uintptr_t)__heap_start);
    nr_printf("[nanort] touch init %d\n", nr_touch_init());
    nr_printf("[nanort] buttons init %d\n", nr_buttons_init());

    int bc = nr_bundle_gather();
    if (bc == NR_BUNDLE_OK)
        bc = nr_bundle_check();
    nr_printf("[nanort] bundle check %d\n", bc);
    if (bc == NR_BUNDLE_NO_TABLE)
        nr_fail("Not started", "nanort.bin is not a nanort bundle.",
                "Its file table is missing, so nothing was started.",
                "Copy nanort.bin to the iOS folder on the iPod again.");
    if (bc == NR_BUNDLE_BAD_PLACE)
        nr_fail("Not started", "nanort.bin was loaded into memory in a way nanort does not expect.",
                "This usually means the iOS app and nanort.bin come from different builds.",
                "Install both from the same kit.");
    if (bc == NR_BUNDLE_DAMAGED)
        nr_fail("Not started", "nanort.bin is damaged.",
                "Its check number does not match, so it was not started.",
                "Copy nanort.bin to the iOS folder on the iPod again.");

    nr_printf("[nanort] heap free %u KiB, largest block %u KiB\n",
              nr_heap_free() / 1024u, nr_heap_largest() / 1024u);
    if (nr_heap_largest() < MIN_HEAP)
        nr_fail("Out of memory", "There is not enough free memory to start the app.",
                "The files packed into nanort.bin take up almost all of it.",
                "Use a smaller model or fewer files.");
    app_main();
    nr_fail("App finished", "The app has ended.", 0, 0);
}
