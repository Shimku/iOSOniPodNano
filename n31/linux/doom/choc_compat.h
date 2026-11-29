/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Included first (gcc -include) when building the Chocolate Doom 3.1.1
 * files Doom's music uses (i_oplmusic.c, midifile.c) against doomgeneric's
 * older headers: the few names those files expect from Chocolate Doom's
 * own headers and SDL.
 */
#ifndef CHOC_COMPAT_H
#define CHOC_COMPAT_H
#include <stddef.h>
#include <stdio.h>
#include "doomtype.h"
#include "i_sound.h"	/* first, so the rename below misses its extern */

#define PACKEDPREFIX
#define PACKED_STRUCT(...) struct __VA_ARGS__ __attribute__((packed))
#define SDL_SwapBE32(x) __builtin_bswap32(x)
#define SDL_SwapBE16(x) __builtin_bswap16(x)
#define M_fopen fopen
#define M_remove remove

typedef enum {
	opl_doom1_1_666,	/* Doom 1 v1.666 */
	opl_doom2_1_666,	/* Doom 2 v1.666, Hexen, Heretic */
	opl_doom_1_9		/* Doom v1.9, Strife */
} opl_driver_ver_t;

void I_SetOPLDriverVer(opl_driver_ver_t ver);
void I_OPL_DevMessages(char *, size_t);
void *I_Realloc(void *ptr, size_t size);

/* doomgeneric's i_sound.h declares a non-const music_opl_module; the
 * player's own const one gets another name (doom_sound.c wraps it) */
#define music_opl_module choc_music_opl_module
#endif
