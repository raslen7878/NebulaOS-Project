#ifndef NEBULA_STDIO_H
#define NEBULA_STDIO_H
#include <stdarg.h>
#include <stddef.h>

/* supports: %d %i %u %x %X %p %s %c %%, with width, '-' and '0' flags */
int printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int snprintf(char *out, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char *out, size_t size, const char *fmt, va_list ap);
int putchar(int c);
int puts(const char *s);

#define EOF (-1)
int getchar(void);
/* reads one line without the newline; returns out, or NULL at end of input */
char *readline(char *out, int size);

#endif
