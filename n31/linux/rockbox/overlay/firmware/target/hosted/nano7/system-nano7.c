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
 * System glue for Rockbox on the iPod nano 7G (Linux). Like
 * system-hosted.c, but power off and reboot simply end Rockbox: the init
 * script (n31/linux/rockbox/init) then restarts the iPod into iOS. Rockbox
 * never starts other programs (see check_rockbox_ro.py).
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "system.h"
#include "mv.h"
#include "button.h"
#include "pcm-internal.h"

/* to make thread-internal.h happy */
uintptr_t *stackbegin;
uintptr_t *stackend;

static void sig_handler(int sig, siginfo_t *siginfo, void *context)
{
    (void)context;
    fprintf(stderr, "rockbox: %s at %p\n", strsignal(sig), siginfo->si_addr);
    _exit(128 + sig);
}

static void leave(int code)
{
    button_close_device();
    fprintf(stderr, "rockbox: exit %d\n", code);
    fflush(NULL);
    _exit(code);
}

void power_off(void)
{
    leave(0);
}

void system_reboot(void)
{
    leave(0);
}

void system_exception_wait(void)
{
    int data;
    /* wait until a button is pressed and released */
    while (button_read_device(&data) != 0)
        usleep(10000);
    while (button_read_device(&data) == 0)
        usleep(10000);
    while (button_read_device(&data) != 0)
        usleep(10000);
}

void system_init(void)
{
    int *s;
    struct sigaction sa;

    /* fake stack, to make thread-internal.h happy */
    stackbegin = stackend = (uintptr_t *)&s;

    memset(&sa, 0, sizeof(sa));
    sigfillset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO;
    sa.sa_sigaction = sig_handler;
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
}

bool hostfs_removable(IF_MD_NONVOID(int drive))
{
    IF_MD((void)drive;)
    return false;
}

bool hostfs_present(IF_MD_NONVOID(int drive))
{
    IF_MD((void)drive;)
    return true;
}

int hostfs_init(void)
{
    return 0;
}

/* nothing to flush: the only writable files are in RAM */
int hostfs_flush(void)
{
    return 0;
}

int volume_partition(int volume)
{
    (void)volume;
    return 0;
}
