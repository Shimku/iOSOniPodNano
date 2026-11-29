/*
 * Rockbox as a Linux program on the iPod nano 7G, on the small Linux of
 * n31/linux (iOSOniPodNano). Rockbox only sees the Linux drivers: the
 * framebuffer, the touch screen and buttons (evdev), the sound card (with
 * the ear-safety ceiling in the kernel driver) and the iPod's files through
 * the read-only flash driver. Nothing here touches the hardware directly.
 *
 * Read-only: Rockbox's root is a RAM folder (PIVOT_ROOT, set up by the
 * init script) with .rockbox (settings, database, resume data; lost at
 * power-off) and "iPod" (the iPod's files, mounted read-only). The file
 * layer refuses to change anything outside the RAM .rockbox folder (see
 * firmware/target/hosted/nano7/ro-guard.c and tools/check_rockbox_ro.py).
 */

#define MODEL_NUMBER 134
#define MODEL_NAME   "iPod nano 7G (Linux)"

#ifndef SIMULATOR
#define CONFIG_PLATFORM (PLATFORM_HOSTED)
#define PIVOT_ROOT "/tmp/rbroot"
#endif

/* RAM-only folder that the read-only guard allows writes in */
#define NANO7_RW_DIR PIVOT_ROOT "/.rockbox"

#define USB_NONE

#define HAVE_LCD_COLOR
#define HAVE_ALBUMART
#define HAVE_BMP_SCALING
#define HAVE_JPEG
#define HAVE_TAGCACHE

/* The panel is 240 x 432 (portrait); Rockbox draws sideways, Home on the
 * right, like the Linux home screen, and lcd-nano7.c turns the picture. */
#define LCD_WIDTH  432
#define LCD_HEIGHT 240
/* sqrt(240^2 + 432^2) / 2.5 = 198 */
#define LCD_DPI 198
#define LCD_DEPTH  32
#define LCD_PIXELFORMAT XRGB8888
#define CONFIG_LCD LCD_NANO7_LINUX

#ifndef BOOTLOADER
#define HAVE_TOUCHSCREEN
#define HAVE_BUTTON_DATA
#endif
#define CONFIG_KEYPAD NANO7_LINUX_PAD

#define CODEC_SIZE 0x100000
#define PLUGIN_BUFFER_SIZE 0x200000

#define AB_REPEAT_ENABLE

/* Sound: the Linux sound card (I2S + DMA to the codec, 16-bit stereo,
 * 44.1 or 48 kHz). The volume range stops at the kernel driver's ceiling
 * (-20 dB; the driver clamps it again). */
#define HAVE_NANO7_LINUX_CODEC
#define HAVE_SW_TONE_CONTROLS
#define HW_SAMPR_CAPS (SAMPR_CAP_48 | SAMPR_CAP_44)

#define CONFIG_STORAGE STORAGE_HOSTFS
#define HOSTFS_VOL_DEC "iPod"

/* No battery reading in this Linux yet */
#define CONFIG_BATTERY_MEASURE 0
#define CONFIG_CHARGING 0
#define NO_LOW_BATTERY_SHUTDOWN

/* Power off ends Rockbox; the init script then restarts the iPod */
#define HAVE_SW_POWEROFF

#define CPU_FREQ 400000000
