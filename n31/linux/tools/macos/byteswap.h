/* byteswap.h for building the Linux kernel's host programs on macOS, which
 * has no such header: the three glibc macros modpost uses, from the
 * compiler's own built-ins. */
#ifndef NANO7_HOST_BYTESWAP_H
#define NANO7_HOST_BYTESWAP_H
#define bswap_16(x) __builtin_bswap16(x)
#define bswap_32(x) __builtin_bswap32(x)
#define bswap_64(x) __builtin_bswap64(x)
#endif
