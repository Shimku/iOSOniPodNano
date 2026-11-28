/* Minimal libc declarations for building h264bsd into libn31vdec without an SDK. */
#ifndef N31_VDEC_STDLIB_H
#define N31_VDEC_STDLIB_H
#include <stddef.h>
void *malloc(size_t n);
void *calloc(size_t a, size_t b);
void *realloc(void *p, size_t n);
void free(void *p);
#endif
