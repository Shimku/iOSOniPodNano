/* llm_sys.h - the few libc/libm calls the engine needs.
 * Host builds use the normal headers. iPhone OS builds (NANOLLM_IOS) have no
 * SDK headers, so the Darwin armv6 prototypes are declared here directly. */
#ifndef LLM_SYS_H
#define LLM_SYS_H
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#ifndef NANOLLM_IOS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/time.h>
typedef off_t llm_off_t;
#else
typedef long long llm_off_t;              /* Darwin off_t is 64-bit */
struct timeval { long tv_sec; int tv_usec; };
void *malloc(size_t); void *calloc(size_t, size_t); void free(void *);
void *memcpy(void *, const void *, size_t); void *memset(void *, int, size_t);
void *memmove(void *, const void *, size_t);
size_t strlen(const char *); int strcmp(const char *, const char *);
int snprintf(char *, size_t, const char *, ...);
void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
void *bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
int open(const char *, int, ...); int close(int);
long read(int, void *, size_t);
llm_off_t lseek(int, llm_off_t, int);
void *mmap(void *, size_t, int, int, int, llm_off_t);
int munmap(void *, size_t);
int gettimeofday(struct timeval *, void *);
float sqrtf(float); float expf(float); float powf(float, float);
float cosf(float); float sinf(float);
#define O_RDONLY 0
#define SEEK_END 2
#define PROT_READ 1
#define MAP_PRIVATE 2
#define MAP_FAILED ((void *)-1)
#endif
#endif
