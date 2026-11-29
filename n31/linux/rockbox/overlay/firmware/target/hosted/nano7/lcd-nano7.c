/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 Nikita Shimkus
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/
/*
 * The Linux framebuffer of the iPod nano 7G: 240 x 432, 32 bits a8r8g8b8,
 * portrait. Rockbox draws a 432 x 240 picture (the iPod held sideways,
 * Home on the right, as on the Linux home screen); view (x, y) is panel
 * (239 - y, x), the same turn as n31/linux/initramfs/ui.h.
 */
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/kd.h>

#include "config.h"
#include "system.h"
#include "lcd.h"
#include "lcd-target.h"
#include "panic.h"

#define PANEL_W 240
#define PANEL_H 432

static uint32_t *fb;
static int fb_stride; /* in pixels */

void lcd_init_device(void)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);

    if (fd < 0 || ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f))
        panicf("Cannot open the framebuffer");
    if (v.xres != PANEL_W || v.yres != PANEL_H || v.bits_per_pixel != 32)
        panicf("Unexpected framebuffer %ux%ux%u", v.xres, v.yres, v.bits_per_pixel);
    fb_stride = f.line_length / 4;
    fb = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (fb == MAP_FAILED)
        panicf("Cannot map the framebuffer");

    /* keep the text console (and its cursor) off the screen */
    fd = open("/dev/tty1", O_RDWR | O_CLOEXEC);
    if (fd >= 0) {
        ioctl(fd, KDSETMODE, KD_GRAPHICS);
        close(fd);
    }
}

void lcd_update_rect(int x, int y, int width, int height)
{
    if (!fb)
        return;
    if (x < 0)
        width += x, x = 0;
    if (y < 0)
        height += y, y = 0;
    if (x + width > LCD_WIDTH)
        width = LCD_WIDTH - x;
    if (y + height > LCD_HEIGHT)
        height = LCD_HEIGHT - y;
    if (width <= 0 || height <= 0)
        return;

    const uint32_t *src = (const uint32_t *)FBADDR(0, 0);
    for (int i = x; i < x + width; i++) {
        uint32_t *col = fb + i * fb_stride + (PANEL_W - 1);
        const uint32_t *s = src + y * LCD_WIDTH + i;
        for (int j = y; j < y + height; j++, s += LCD_WIDTH)
            col[-j] = *s | 0xff000000u;
    }
}

void lcd_update(void)
{
    lcd_update_rect(0, 0, LCD_WIDTH, LCD_HEIGHT);
}
