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
 * Read-only guard for Rockbox on the iPod nano 7G.
 *
 * Rockbox is linked with -Wl,--wrap=NAME for every C library function
 * that can create, change or remove a file (the list is NANO7_RO_WRAP in
 * the target's make file and in tools/check_rockbox_ro.py). Every call goes
 * through the matching __wrap_NAME below, which refuses (EROFS) anything
 * that would change a file outside NANO7_RW_DIR, the RAM folder with
 * Rockbox's settings and database. Opening files to read is not limited.
 * Devices: only the framebuffer, the sound card and the input devices may
 * be opened for writing (never the flash device, /dev/nanda).
 *
 * tools/check_rockbox_ro.py checks after the build that no part of Rockbox
 * or its codecs reaches one of these functions any other way, so the build
 * fails if a new write path appears. The iPod's files are also mounted
 * read-only and the Linux flash driver has no way to write.
 */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "config.h"

#ifndef NANO7_RW_DIR
#error NANO7_RW_DIR is not set
#endif

static const char rw_dir[] = NANO7_RW_DIR;

/* devices Rockbox may open for writing (exact names or folders) */
static const char *const rw_devices[] = {
    "/dev/fb0", "/dev/tty1", "/dev/snd/pcmC0D0p", "/dev/snd/controlC0", NULL
};

unsigned long nano7_ro_refused;

static void refused(const char *what, const char *path)
{
    nano7_ro_refused++;
    fprintf(stderr, "ro-guard: refused %s %s\n", what, path ? path : "(null)");
    errno = EROFS;
}

static int in_rw_dir(const char *p)
{
    size_t n = sizeof(rw_dir) - 1;
    return strncmp(p, rw_dir, n) == 0 && (p[n] == '/' || p[n] == '\0');
}

/* 1 if changing 'path' is allowed: its folder, with links and ".."
 * resolved, is NANO7_RW_DIR or below it, and the last part is a name. */
static int path_ok(const char *path)
{
    char dir[PATH_MAX], real[PATH_MAX];
    const char *base;
    size_t len;

    if (!path || path[0] != '/')
        return 0;
    len = strlen(path);
    while (len > 1 && path[len - 1] == '/')
        len--;
    if (len >= sizeof(dir))
        return 0;
    memcpy(dir, path, len);
    dir[len] = '\0';
    char *slash = strrchr(dir, '/');
    base = slash + 1;
    if (!strcmp(base, ".") || !strcmp(base, "..") || !*base)
        return 0;
    if (slash == dir)
        return 0; /* nothing in / itself */
    *slash = '\0';
    if (!realpath(dir, real))
        return 0;
    if (strlen(real) + 1 + strlen(base) >= sizeof(real))
        return 0;
    strcat(real, "/");
    strcat(real, base);
    return in_rw_dir(real);
}

static int device_ok(const char *path)
{
    for (int i = 0; rw_devices[i]; i++)
        if (!strcmp(path, rw_devices[i]))
            return 1;
    return 0;
}

static int open_writes(int flags)
{
    return (flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC | O_APPEND));
}

static int open_ok(const char *path, int flags)
{
    if (!open_writes(flags))
        return 1;
    if (path && !(flags & (O_CREAT | O_TRUNC | O_APPEND)) && device_ok(path))
        return 1;
    return path_ok(path);
}

int __real_open(const char *path, int flags, ...);
int __wrap_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    if (!open_ok(path, flags)) {
        refused("open", path);
        return -1;
    }
    return __real_open(path, flags, mode);
}

int __real_openat(int dirfd, const char *path, int flags, ...);
int __wrap_openat(int dirfd, const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    if (open_writes(flags) && (!path || path[0] != '/' || !open_ok(path, flags))) {
        refused("openat", path);
        return -1;
    }
    return __real_openat(dirfd, path, flags, mode);
}

int __real_creat(const char *path, mode_t mode);
int __wrap_creat(const char *path, mode_t mode)
{
    if (!path_ok(path)) {
        refused("creat", path);
        return -1;
    }
    return __real_creat(path, mode);
}

static int fmode_writes(const char *mode)
{
    return mode && (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+'));
}

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (fmode_writes(mode) && !path_ok(path)) {
        refused("fopen", path);
        return NULL;
    }
    return __real_fopen(path, mode);
}

FILE *__real_freopen(const char *path, const char *mode, FILE *f);
FILE *__wrap_freopen(const char *path, const char *mode, FILE *f)
{
    if (fmode_writes(mode) && !path_ok(path)) {
        refused("freopen", path);
        return NULL;
    }
    return __real_freopen(path, mode, f);
}

#define GUARD1(name, args, call, path)                  int __real_##name args;                             int __wrap_##name args                              {                                                       if (!path_ok(path)) {                                   refused(#name, path);                               return -1;                                      }                                                   return __real_##name call;                      }

GUARD1(unlink, (const char *p), (p), p)
GUARD1(remove, (const char *p), (p), p)
GUARD1(rmdir, (const char *p), (p), p)
GUARD1(mkdir, (const char *p, mode_t m), (p, m), p)
GUARD1(truncate, (const char *p, off_t l), (p, l), p)
GUARD1(chmod, (const char *p, mode_t m), (p, m), p)
GUARD1(chown, (const char *p, uid_t u, gid_t g), (p, u, g), p)
GUARD1(lchown, (const char *p, uid_t u, gid_t g), (p, u, g), p)
GUARD1(mknod, (const char *p, mode_t m, dev_t d), (p, m, d), p)
GUARD1(mkfifo, (const char *p, mode_t m), (p, m), p)
GUARD1(utime, (const char *p, const void *t), (p, t), p)
GUARD1(utimes, (const char *p, const void *t), (p, t), p)
GUARD1(lutimes, (const char *p, const void *t), (p, t), p)
/* musl's 64-bit time forms of the calls above */
GUARD1(__utime64, (const char *p, const void *t), (p, t), p)
GUARD1(__utimes_time64, (const char *p, const void *t), (p, t), p)
GUARD1(__lutimes_time64, (const char *p, const void *t), (p, t), p)

#define GUARD2(name, args, call, a, b)                  int __real_##name args;                             int __wrap_##name args                              {                                                       if (!path_ok(a) || !path_ok(b)) {                       refused(#name, path_ok(a) ? b : a);                 return -1;                                      }                                                   return __real_##name call;                      }

GUARD2(rename, (const char *a, const char *b), (a, b), a, b)
GUARD2(link, (const char *a, const char *b), (a, b), a, b)
GUARD2(symlink, (const char *a, const char *b), (a, b), b, b)

/* the *at() forms: only with absolute paths */
#define GUARDAT(name, args, call, p)                    int __real_##name args;                             int __wrap_##name args                              {                                                       if (!p || p[0] != '/' || !path_ok(p)) {                 refused(#name, p);                                  return -1;                                      }                                                   return __real_##name call;                      }

GUARDAT(unlinkat, (int d, const char *p, int f), (d, p, f), p)
GUARDAT(mkdirat, (int d, const char *p, mode_t m), (d, p, m), p)
GUARDAT(fchmodat, (int d, const char *p, mode_t m, int f), (d, p, m, f), p)
GUARDAT(fchownat, (int d, const char *p, uid_t u, gid_t g, int f), (d, p, u, g, f), p)
GUARDAT(utimensat, (int d, const char *p, const void *t, int f), (d, p, t, f), p)
GUARDAT(mknodat, (int d, const char *p, mode_t m, dev_t v), (d, p, m, v), p)
GUARDAT(futimesat, (int d, const char *p, const void *t), (d, p, t), p)
GUARDAT(__utimensat_time64, (int d, const char *p, const void *t, int f), (d, p, t, f), p)
GUARDAT(__futimesat_time64, (int d, const char *p, const void *t), (d, p, t), p)

int __real_renameat(int da, const char *a, int db, const char *b);
int __wrap_renameat(int da, const char *a, int db, const char *b)
{
    if (!a || !b || a[0] != '/' || b[0] != '/' || !path_ok(a) || !path_ok(b)) {
        refused("renameat", a);
        return -1;
    }
    return __real_renameat(da, a, db, b);
}
