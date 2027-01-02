#pragma once
#include <stddef.h>
#define malloc qjs_malloc                  /* ext2.c has its own malloc */
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
void abort(void) __attribute__((noreturn));
#define alloca __builtin_alloca
static inline int abs(int x) { return x < 0 ? -x : x; }
