/* SPDX-License-Identifier: MIT */
/* Portable engine for WollyMonjac/Tiny-2.1 (TINY.BIN, TNY2 format).
 * Same letter-at-a-time network as dos/TINY.C. Code is new; the weight
 * file keeps the project's own data licences (see DATA_LICENSES.md). */
#ifndef TINY21_H
#define TINY21_H

#include <stddef.h>
#include <stdint.h>

#define T21_VOCAB 97
#define T21_CTX   128
#define T21_MAXQ  72
#define T21_MAGIC "TNY2"

typedef void (*tiny21_letter_fn)(int c, void *user);

typedef struct Tiny21 Tiny21;

/* Load a TNY2 blob already in memory (the file stays owned by the caller). */
Tiny21 *tiny21_open_mem(const uint8_t *blob, size_t size, char *err, size_t errn);
/* Load from a file path. */
Tiny21 *tiny21_open_file(const char *path, char *err, size_t errn);
void    tiny21_close(Tiny21 *t);

/* 0 = always the surest letter (default). 1 to 9 = more varied wording. */
void    tiny21_set_creativity(Tiny21 *t, int c);
int     tiny21_creativity(const Tiny21 *t);
void    tiny21_set_seed(Tiny21 *t, uint64_t seed);

/* Fold a typed line the way TINY.C clean() does. Writes at most T21_MAXQ
 * letters plus a NUL. Returns the length, or 0 if nothing is left. */
int     tiny21_clean(const char *line, char *q, int qcap);

/* Answer one question (no multi-turn memory). out is NUL-terminated.
 * Returns the number of letters, or -1 on error. *secs is wall time. */
int     tiny21_think(Tiny21 *t, const char *q, char *out, int outcap,
                     tiny21_letter_fn on_letter, void *user, double *secs,
                     double *first_secs);

int     tiny21_dim(const Tiny21 *t);
int     tiny21_layers(const Tiny21 *t);
int     tiny21_hidden(const Tiny21 *t);
size_t  tiny21_file_bytes(const Tiny21 *t);
size_t  tiny21_work_bytes(const Tiny21 *t); /* KV + buffers, after open */

#endif
