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
 * Buttons and touch screen of the iPod nano 7G through Linux evdev:
 * "iPod nano buttons" (KEY_HOME, KEY_POWER, KEY_PLAYPAUSE, KEY_VOLUMEUP,
 * KEY_VOLUMEDOWN) and "iPod nano touch screen" (ABS_X 0..239, ABS_Y
 * 0..431, BTN_TOUCH), both from n31/linux/kernel/arch/arm/mach-nano7.
 * Touch points are turned like the picture: view (x, y) = (ty, 239 - tx).
 */
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

#include "config.h"
#include "button.h"
#include "kernel.h"
#include "touchscreen.h"

static int fd_buttons = -1, fd_touch = -1;
static int buttons;
static int touch_x, touch_y, touch_down;
static bool touch_enabled = true;

void touchscreen_enable_device(bool en)
{
    touch_enabled = en;
}

static void open_inputs(void)
{
    for (int i = 0; i < 8; i++) {
        char path[32], name[64] = "";
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        if (fd_buttons < 0 && strstr(name, "buttons"))
            fd_buttons = fd;
        else if (fd_touch < 0 && strstr(name, "touch"))
            fd_touch = fd;
        else
            close(fd);
    }
}

void button_init_device(void)
{
    open_inputs();
}

void button_close_device(void)
{
    if (fd_buttons >= 0)
        close(fd_buttons);
    if (fd_touch >= 0)
        close(fd_touch);
    fd_buttons = fd_touch = -1;
}

static int key_to_button(int code)
{
    switch (code) {
    case KEY_HOME:       return BUTTON_HOME;
    case KEY_PLAYPAUSE:  return BUTTON_PLAY;
    case KEY_VOLUMEUP:   return BUTTON_VOL_UP;
    case KEY_VOLUMEDOWN: return BUTTON_VOL_DOWN;
    case KEY_POWER:      return BUTTON_POWER;
    default:             return 0;
    }
}

static void drain(int fd)
{
    struct input_event e;

    while (fd >= 0 && read(fd, &e, sizeof(e)) == (ssize_t)sizeof(e)) {
        if (e.type == EV_KEY && e.code == BTN_TOUCH) {
            touch_down = !!e.value;
        } else if (e.type == EV_KEY) {
            int b = key_to_button(e.code);
            if (e.value)
                buttons |= b;
            else
                buttons &= ~b;
        } else if (e.type == EV_ABS && e.code == ABS_X) {
            touch_y = (LCD_HEIGHT - 1) - e.value;
        } else if (e.type == EV_ABS && e.code == ABS_Y) {
            touch_x = e.value;
        }
    }
}

int button_read_device(int *data)
{
    drain(fd_buttons);
    drain(fd_touch);

    int btn = buttons;
    if (touch_down && touch_enabled) {
        int x = touch_x < 0 ? 0 : touch_x >= LCD_WIDTH ? LCD_WIDTH - 1 : touch_x;
        int y = touch_y < 0 ? 0 : touch_y >= LCD_HEIGHT ? LCD_HEIGHT - 1 : touch_y;
        btn |= touchscreen_to_pixels(x, y, data);
    }
    return btn;
}

bool headphones_inserted(void)
{
    return true;
}
