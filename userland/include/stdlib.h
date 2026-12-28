#ifndef NEBULA_STDLIB_H
#define NEBULA_STDLIB_H
#include <stddef.h>

void exit(int status) __attribute__((noreturn));
void *malloc(size_t size);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t size);
void free(void *p);
int  atoi(const char *s);
char *getenv(const char *name);

#endif
