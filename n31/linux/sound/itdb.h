/* SPDX-License-Identifier: GPL-2.0 */
/*
 * itdb.h: reads the iPod's own music library, read-only: the track list
 * of iPod_Control/iTunes/iTunesCDB (zlib-compressed, as the nano 6G/7G
 * have it) or iTunesDB. Format as documented by the iPodLinux wiki and
 * libgpod: mhbd > mhsd (type 1) > mhlt > mhit (one per track) > mhod
 * (strings: 1 title, 2 location, 3 album, 4 artist, 5 genre).
 */
#ifndef ITDB_H
#define ITDB_H

struct track {
	char *title, *artist, *album, *genre;
	char *path;		/* full path under the mount point */
	unsigned int ms, track_nr, year, id;
};

struct library {
	struct track *t;
	int n;
	char source[64];	/* "iTunesCDB (compressed)" */
};

/* 0 when a library was read (it may have no tracks); -1 with a reason */
int itdb_load(struct library *lib, const char *mount, char *err, int errlen);
void itdb_free(struct library *lib);
#endif
