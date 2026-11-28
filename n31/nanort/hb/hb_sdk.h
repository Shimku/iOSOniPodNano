/* The part of the NanoApps SDK API (github.com/nfzerox/NanoApps, sdk/) that
 * nanort provides, so raw-surface apps build for full-memory mode unchanged.
 * Declarations match the SDK's; implementations are in hb_compat.c. */
#ifndef NANORT_HB_SDK_H
#define NANORT_HB_SDK_H
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    HB_BTN_VOL_UP     = 0,
    HB_BTN_VOL_DOWN   = 1,
    HB_BTN_HOME       = 2,
    HB_BTN_POWER      = 3,
    HB_BTN_PLAY_PAUSE = 4,
} hb_button_t;

bool hb_button_pressed(hb_button_t btn);
const uint8_t *hb_font8x8_glyph(int c);
bool hb_fs_exists(const char *path);
uint32_t hb_fs_size(const char *path);
uint32_t hb_fs_read(const char *path, void *buf, uint32_t max_size);
uint32_t hb_fs_read_chunked(const char *path, void *buf, uint32_t max_size);
const void *hb_fs_map(const char *path, uint32_t *size);   /* nanort extra */
uint32_t hb_time_uptime_us(void);
uint32_t hb_time_uptime_ms(void);
void hb_trace_init(void);
void hb_trace_log(const char *tag, uint32_t v1, uint32_t v2);
#endif
