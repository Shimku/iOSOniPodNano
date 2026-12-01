/* Included first in every Linux kernel host program built on macOS
 * (Makefile, on macOS only). Linux-only names those programs use:
 * - O_LARGEFILE: macOS files are 64-bit already, so it is 0;
 * - copy_file_range(): usr/gen_init_cpio.c falls back to read and write
 *   when it fails, so here it always fails with ENOSYS (same output bytes). */
#ifndef NANO7_DARWIN_HOST_H
#define NANO7_DARWIN_HOST_H
#include <errno.h>
#include <fcntl.h>
#include <sys/types.h>
#ifndef O_LARGEFILE
#define O_LARGEFILE 0
#endif
static inline ssize_t copy_file_range(int fd_in, off_t *off_in, int fd_out, off_t *off_out,
                                      size_t len, unsigned int flags)
{
	(void)fd_in; (void)off_in; (void)fd_out; (void)off_out; (void)len; (void)flags;
	errno = ENOSYS;
	return -1;
}
#endif
