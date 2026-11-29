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
 * Volume of the iPod nano 7G's Linux sound card: the "Headphone Playback
 * Volume" control in whole dB. Rockbox's range ends at -20 dB, the kernel
 * driver's ear-safety ceiling, and the driver clamps any higher value
 * again (nano7_audio.max_db). Mute is the "Headphone Playback Switch".
 */
#include "config.h"
#include "audiohw.h"
#include "system.h"

#include "nanosnd.h"

static int muted = -1;

void audiohw_preinit(void)
{
}

void audiohw_postinit(void)
{
    audiohw_mute(false);
}

void audiohw_close(void)
{
}

void audiohw_set_frequency(int fsel)
{
    (void)fsel;
}

void audiohw_mute(int mute)
{
    long on = !mute;

    if (muted == mute)
        return;
    muted = mute;
    nsnd_ctl(NSND_SWITCH, 1, &on, NULL, NULL);
}

/* vol_l, vol_r in tenths of a dB */
void audiohw_set_volume(int vol_l, int vol_r)
{
    long db = MAX(vol_l, vol_r) / 10;

    if (db > NANO7_VOLUME_MAX_DB)
        db = NANO7_VOLUME_MAX_DB;
    if (db < NANO7_VOLUME_MIN_DB)
        db = NANO7_VOLUME_MIN_DB;
    nsnd_ctl(NSND_VOLUME, 1, &db, NULL, NULL);
}
