// SPDX-License-Identifier: GPL-2.0
/* itdb.c: see itdb.h. Only reads; the file is opened read-only. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#include "itdb.h"

#define MAX_DB (32u << 20)

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static uint8_t *slurp(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	uint8_t *b = NULL;
	long n;

	if (!f)
		return NULL;
	if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0 && (size_t)n <= MAX_DB &&
	    !fseek(f, 0, SEEK_SET) && (b = malloc(n)) && fread(b, 1, n, f) == (size_t)n)
		*len = n;
	else {
		free(b);
		b = NULL;
	}
	fclose(f);
	return b;
}

/* iTunesCDB: the mhbd header as is, then the rest as one zlib stream */
static uint8_t *inflate_db(uint8_t *b, size_t *len, char *err, int el)
{
	uint32_t hl = le32(b + 4), total = le32(b + 8);
	uint8_t *out;
	z_stream z;
	int r;

	if (hl < 0xa9 || hl > *len || total < hl || total > MAX_DB) {
		snprintf(err, el, "compressed library header not understood");
		return NULL;
	}
	out = malloc(total);
	if (!out)
		return NULL;
	memcpy(out, b, hl);
	memset(&z, 0, sizeof(z));
	z.next_in = b + hl;
	z.avail_in = *len - hl;
	z.next_out = out + hl;
	z.avail_out = total - hl;
	if (inflateInit(&z) != Z_OK) {
		free(out);
		return NULL;
	}
	r = inflate(&z, Z_FINISH);
	inflateEnd(&z);
	if (r != Z_STREAM_END) {
		snprintf(err, el, "compressed library is damaged (zlib %d)", r);
		free(out);
		return NULL;
	}
	*len = hl + z.total_out;
	return out;
}

/* UTF-16LE (or UTF-8) mhod string to a new UTF-8 string */
static char *mhod_string(const uint8_t *m, size_t room)
{
	uint32_t hl = le32(m + 4), kind, n;
	const uint8_t *s;
	char *o;
	size_t k = 0;

	if (hl < 0x18 || hl + 16 > room)
		return NULL;
	kind = le32(m + hl);
	n = le32(m + hl + 4);
	s = m + hl + 16;
	if (n > room - hl - 16 || n > 4096)
		return NULL;
	if (kind == 2) {
		o = malloc(n + 1);
		if (o) {
			memcpy(o, s, n);
			o[n] = 0;
		}
		return o;
	}
	o = malloc(n * 2 + 1);			/* 2 UTF-16 bytes -> at most 4 */
	if (!o)
		return NULL;
	for (uint32_t i = 0; i + 1 < n; i += 2) {
		unsigned u = s[i] | s[i + 1] << 8;

		if (u >= 0xd800 && u < 0xdc00 && i + 3 < n) {	/* surrogate pair */
			unsigned lo = s[i + 2] | s[i + 3] << 8;

			if (lo >= 0xdc00 && lo < 0xe000) {
				u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
				i += 2;
			}
		}
		if (u < 0x80)
			o[k++] = u;
		else if (u < 0x800) {
			o[k++] = 0xc0 | u >> 6;
			o[k++] = 0x80 | (u & 0x3f);
		} else if (u < 0x10000) {
			o[k++] = 0xe0 | u >> 12;
			o[k++] = 0x80 | (u >> 6 & 0x3f);
			o[k++] = 0x80 | (u & 0x3f);
		} else {
			o[k++] = 0xf0 | u >> 18;
			o[k++] = 0x80 | (u >> 12 & 0x3f);
			o[k++] = 0x80 | (u >> 6 & 0x3f);
			o[k++] = 0x80 | (u & 0x3f);
		}
	}
	o[k] = 0;
	return o;
}

/* ":iPod_Control:Music:F00:ABCD.mp3" -> "/mnt/ipod/iPod_Control/Music/F00/ABCD.mp3" */
static char *ipod_path(const char *mount, const char *loc)
{
	size_t n = strlen(mount) + strlen(loc) + 2;
	char *p = malloc(n), *q;

	if (!p)
		return NULL;
	snprintf(p, n, "%s%s%s", mount, loc[0] == ':' ? "" : "/", loc);
	for (q = p + strlen(mount); *q; q++)
		if (*q == ':')
			*q = '/';
	return p;
}

static int parse(struct library *lib, const uint8_t *b, size_t len, const char *mount, char *err, int el)
{
	uint32_t hl = le32(b + 4), nsd = le32(b + 20), off = hl;
	int cap = 0;

	for (uint32_t i = 0; i < nsd && off + 16 <= len; i++) {
		const uint8_t *sd = b + off;
		uint32_t sdl = le32(sd + 8), sdh = le32(sd + 4);

		if (memcmp(sd, "mhsd", 4) || sdl < sdh || off + sdl > len)
			break;
		if (le32(sd + 12) == 1 && !memcmp(sd + sdh, "mhlt", 4)) {
			const uint8_t *lt = sd + sdh;
			uint32_t nt = le32(lt + 8), p = off + sdh + le32(lt + 4);

			for (uint32_t t = 0; t < nt && p + 16 <= off + sdl; t++) {
				const uint8_t *it = b + p;
				uint32_t ih = le32(it + 4), il = le32(it + 8), nm = le32(it + 12), q = p + ih;
				struct track tr = { 0 };
				char *loc = NULL;

				if (memcmp(it, "mhit", 4) || il < ih || p + il > len || ih < 0x2c)
					break;
				tr.id = le32(it + 16);
				tr.ms = le32(it + 40);
				tr.track_nr = le32(it + 44);
				tr.year = ih >= 0x38 ? le32(it + 52) : 0;
				for (uint32_t k = 0; k < nm && q + 24 <= p + il; k++) {
					const uint8_t *m = b + q;
					uint32_t ml = le32(m + 8);
					char **dst = NULL;

					if (memcmp(m, "mhod", 4) || ml < 0x18 || q + ml > p + il)
						break;
					switch (le32(m + 12)) {
					case 1: dst = &tr.title; break;
					case 2: dst = &loc; break;
					case 3: dst = &tr.album; break;
					case 4: dst = &tr.artist; break;
					case 5: dst = &tr.genre; break;
					}
					if (dst && !*dst)
						*dst = mhod_string(m, ml);
					q += ml;
				}
				if (loc) {
					tr.path = ipod_path(mount, loc);
					free(loc);
				}
				if (!tr.path) {			/* nothing to play */
					free(tr.title); free(tr.album); free(tr.artist); free(tr.genre);
				} else {
					if (lib->n == cap) {
						cap = cap ? cap * 2 : 64;
						lib->t = realloc(lib->t, cap * sizeof(*lib->t));
						if (!lib->t)
							return -1;
					}
					if (!tr.title) {
						const char *s = strrchr(tr.path, '/');

						tr.title = strdup(s ? s + 1 : tr.path);
					}
					lib->t[lib->n++] = tr;
				}
				p += il;
			}
		}
		off += sdl;
	}
	(void)err;
	(void)el;
	return 0;
}

static const char *nz(const char *s) { return s ? s : ""; }

static int by_artist(const void *a, const void *b)
{
	const struct track *x = a, *y = b;
	int r = strcasecmp(nz(x->artist), nz(y->artist));

	if (!r)
		r = strcasecmp(nz(x->album), nz(y->album));
	if (!r)
		r = (int)x->track_nr - (int)y->track_nr;
	if (!r)
		r = strcasecmp(nz(x->title), nz(y->title));
	return r;
}

int itdb_load(struct library *lib, const char *mount, char *err, int el)
{
	static const char *const names[] = { "iTunesCDB", "iTunesDB" };
	char path[256];
	uint8_t *b = NULL;
	size_t len = 0;
	unsigned int i;
	int r;

	memset(lib, 0, sizeof(*lib));
	snprintf(err, el, "no music library on the iPod");
	for (i = 0; i < 2 && !b; i++) {
		snprintf(path, sizeof(path), "%s/iPod_Control/iTunes/%s", mount, names[i]);
		b = slurp(path, &len);
	}
	if (!b)
		return -1;
	i--;
	if (len < 0xa9 || memcmp(b, "mhbd", 4)) {
		snprintf(err, el, "%s is not an iPod music library", names[i]);
		free(b);
		return -1;
	}
	if (b[0xa8] == 1) {			/* compressed */
		uint8_t *u = inflate_db(b, &len, err, el);

		free(b);
		if (!u)
			return -1;
		b = u;
		snprintf(lib->source, sizeof(lib->source), "%s (compressed)", names[i]);
	} else {
		snprintf(lib->source, sizeof(lib->source), "%s", names[i]);
	}
	r = parse(lib, b, len, mount, err, el);
	free(b);
	if (r < 0)
		return -1;
	qsort(lib->t, lib->n, sizeof(*lib->t), by_artist);
	return 0;
}

void itdb_free(struct library *lib)
{
	for (int i = 0; i < lib->n; i++) {
		free(lib->t[i].title);
		free(lib->t[i].artist);
		free(lib->t[i].album);
		free(lib->t[i].genre);
		free(lib->t[i].path);
	}
	free(lib->t);
	memset(lib, 0, sizeof(*lib));
}
