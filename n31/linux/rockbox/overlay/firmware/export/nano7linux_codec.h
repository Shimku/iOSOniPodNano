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
#ifndef __NANO7LINUX_CODEC_H__
#define __NANO7LINUX_CODEC_H__

/* Whole dB. The top is the kernel driver's ear-safety ceiling (-20 dB);
 * the driver also refuses anything above it. */
#define NANO7_VOLUME_MIN_DB  (-76)
#define NANO7_VOLUME_MAX_DB  (-20)

#define AUDIOHW_CAPS 0
AUDIOHW_SETTING(VOLUME, "dB", 0, 1, -76, -20, -36)

void audiohw_mute(int mute);

#endif /* __NANO7LINUX_CODEC_H__ */
