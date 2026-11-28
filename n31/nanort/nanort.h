/* nanort: a small bare-metal runtime for the iPod nano 7G, booted by the
 * same xboot handoff as iOS, so an app gets the whole 64 MiB of DRAM. */
#ifndef NANORT_H
#define NANORT_H
#include <stdint.h>
#include <stddef.h>

#define NR_LCD_W 240
#define NR_LCD_H 432

/* memory map (physical = virtual) */
#define NR_DRAM_BASE   0x08000000u
#define NR_BUNDLE_BASE 0x09e00000u   /* where the bundle is loaded */
#define NR_RESERVED    0x0bd00000u   /* page table + stacks above this */
#define NR_FB0         0x0be00000u   /* 240 x 432 x 4 = 414720 bytes */
#define NR_FB1         0x0bd20000u   /* second buffer, inside the reserved area */
#define NR_LOGBUF      0x0bf00000u

/* console / time */
void     nr_putc(char c);
void     nr_puts(const char *s);
void     nr_printf(const char *fmt, ...);
uint64_t nr_time_us(void);
void     nr_delay_us(uint32_t us);

/* display: draw into nr_fb(), then nr_present() */
uint32_t *nr_fb(void);
void      nr_present(void);
void      nr_dcache_clean_range(const void *p, uint32_t n);

/* touch: returns 1 and fills x/y/down when a new report arrived */
typedef struct { int x, y, down; } nr_touch_t;
int  nr_touch_init(void);
int  nr_touch_poll(nr_touch_t *t);

/* buttons (Home, Power/sleep, Play/Pause, Vol+, Vol-) */
#define NR_BTN_HOME    (1u << 0)
#define NR_BTN_POWER   (1u << 1)
#define NR_BTN_PLAY    (1u << 2)
#define NR_BTN_VOLUP   (1u << 3)
#define NR_BTN_VOLDOWN (1u << 4)
int      nr_buttons_init(void);
uint32_t nr_buttons(void);
int      nr_pmu_read(uint8_t reg, uint8_t *out, uint32_t len);
int      nr_pmu_write(uint8_t reg, uint8_t val);

/* system keys, call once per frame: Home held 2 s restarts into the iPod's
 * own software, Power turns the screen off and on. Returns 1 while the
 * screen is off (the app should skip drawing and presenting). */
int  nr_system_poll(void);
/* restart into the iPod's own software (watchdog reset, as iOS does) */
void nr_restart_to_ipod(void) __attribute__((noreturn));
/* full-screen error message; waits for Home (hold) and then restarts.
 * Never returns. */
void nr_fail(const char *title, const char *l1, const char *l2, const char *l3) __attribute__((noreturn));
/* finish the frame on screen (the panel stops reading) */
void nr_present_wait(void);

/* memory: everything not used by the image, the bundle files and the
 * frame buffer is one heap */
void    *nr_alloc(uint32_t n);
void     nr_free(void *p);
uint32_t nr_heap_free(void);
uint32_t nr_heap_largest(void);

/* files packed into the bundle by pack.py (read-only) */
const void *nr_file(const char *path, uint32_t *size);
/* check the bundle: 0 = fine, else NR_BUNDLE_* */
enum { NR_BUNDLE_OK = 0, NR_BUNDLE_NO_TABLE, NR_BUNDLE_BAD_PLACE, NR_BUNDLE_DAMAGED };
int nr_bundle_check(void);
/* join a bundle the loader put in two pieces; call before nr_bundle_check */
int nr_bundle_gather(void);

/* boot args command line from the bundle */
const char *nr_cmdline(void);

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, size_t n);
#endif
