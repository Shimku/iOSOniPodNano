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
 * Playback on the iPod nano 7G's Linux sound card (I2S + DMA to the codec;
 * n31/linux/kernel/arch/arm/mach-nano7/audio.c) with the small ALSA client
 * nanosnd.h from n31/linux/sound (copied next to this file at build time).
 * A thread takes Rockbox's buffers and writes them to the card, in the
 * style of pcm-ibasso.c. When Bluetooth headphones were connected before
 * Rockbox started (rockbox/init), nanosnd.h sends the sound there instead
 * (n31/linux/bt), and back to the card if they go away.
 */
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <unistd.h>

#include "config.h"
#include "debug.h"
#include "panic.h"
#include "pcm.h"
#include "pcm-internal.h"
#include "pcm_sampr.h"
#include "pcm_sink.h"
#include "audiohw.h"

#include "nanosnd.h"

#define PERIOD_FRAMES 1024
#define PERIODS       4

static struct nsnd snd = { .fd = -1 };
static unsigned int snd_rate;

static const void *pcm_buf;
static size_t pcm_buf_size;

static volatile sig_atomic_t dma_stopped = 1;
static volatile sig_atomic_t dma_locked = 1;
static pthread_mutex_t dma_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t dma_cond = PTHREAD_COND_INITIALIZER;
static pthread_t pcm_thread;

static void open_card(unsigned int rate)
{
    if (snd.fd >= 0 && snd_rate == rate)
        return;
    nsnd_close(&snd, 0);
    int r = nsnd_open(&snd, rate, PERIOD_FRAMES, PERIODS);
    if (r < 0)
        panicf("sound card: open at %u Hz failed (%d)", rate, r);
    snd_rate = rate;
}

static void *pcm_thread_run(void *unused)
{
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&dma_mtx);
        while (dma_stopped || dma_locked)
            pthread_cond_wait(&dma_cond, &dma_mtx);
        pthread_mutex_unlock(&dma_mtx);

        if (pcm_buf_size == 0) {
            if (!pcm_play_dma_complete_callback(PCM_DMAST_OK, &pcm_buf, &pcm_buf_size)) {
                usleep(10000);
                continue;
            }
        }
        pcm_play_dma_status_callback(PCM_DMAST_STARTED);

        if (nsnd_write(&snd, pcm_buf, pcm_buf_size / 4) < 0) {
            /* Bluetooth headphones gone ("bt" removed the route): back
             * to the wired card (an exact device name, so the read-only
             * guard needs no folder lookup on this thread) */
            if (snd.bt && access(NSND_BT_ROUTE, F_OK)) {
                pthread_mutex_lock(&dma_mtx);
                unsigned int rate = snd_rate;
                nsnd_close(&snd, 0);
                if (nsnd_open(&snd, rate, PERIOD_FRAMES, PERIODS) < 0)
                    snd.fd = -1;
                pthread_mutex_unlock(&dma_mtx);
            }
            usleep(10000);
            continue;
        }
        pcm_buf_size = 0;
    }
    return NULL;
}

static void sink_dma_init(void)
{
    open_card(hw_freq_sampr[HW_FREQ_DEFAULT]);
    pthread_mutex_lock(&dma_mtx);
    dma_stopped = 1;
    dma_locked = 1;
    pthread_create(&pcm_thread, NULL, pcm_thread_run, NULL);
    pthread_mutex_unlock(&dma_mtx);
}

static int lock_count = -10000; /* no locking before postinit */

static void sink_dma_postinit(void)
{
    lock_count = 0;
}

static void sink_set_freq(uint16_t freq)
{
    pthread_mutex_lock(&dma_mtx);
    open_card(hw_freq_sampr[freq]);
    pthread_mutex_unlock(&dma_mtx);
}

static void sink_lock(void)
{
    if (++lock_count == 1) {
        pthread_mutex_lock(&dma_mtx);
        dma_locked = 1;
        pthread_mutex_unlock(&dma_mtx);
    }
}

static void sink_unlock(void)
{
    if (--lock_count == 0) {
        pthread_mutex_lock(&dma_mtx);
        dma_locked = 0;
        pthread_cond_signal(&dma_cond);
        pthread_mutex_unlock(&dma_mtx);
    }
}

static void sink_dma_start(const void *addr, size_t size)
{
    pcm_buf = addr;
    pcm_buf_size = size;
    pthread_mutex_lock(&dma_mtx);
    dma_stopped = 0;
    pthread_cond_signal(&dma_cond);
    pthread_mutex_unlock(&dma_mtx);
}

static void sink_dma_stop(void)
{
    pthread_mutex_lock(&dma_mtx);
    dma_stopped = 1;
    pcm_buf_size = 0;
    pthread_mutex_unlock(&dma_mtx);
}

void pcm_close_device(void)
{
    pthread_mutex_lock(&dma_mtx);
    dma_stopped = 1;
    nsnd_close(&snd, 0);
    pthread_mutex_unlock(&dma_mtx);
}

struct pcm_sink builtin_pcm_sink = {
    .caps = {
        .samprs       = hw_freq_sampr,
        .num_samprs   = HW_NUM_FREQ,
        .default_freq = HW_FREQ_DEFAULT,
        .volume_type  = PCM_NATIVE_VOLUME_TYPE,
    },
    .ops = {
        .init     = sink_dma_init,
        .postinit = sink_dma_postinit,
        .set_freq = sink_set_freq,
        .lock     = sink_lock,
        .unlock   = sink_unlock,
        .play     = sink_dma_start,
        .stop     = sink_dma_stop,
    },
};
