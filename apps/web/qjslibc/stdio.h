#pragma once
#include <stdarg.h>
#include <stddef.h>
typedef struct qjs_file FILE;
#define stdout ((FILE *)1)
#define stderr ((FILE *)2)
/* lib/stdio.c already has some of these names, with fewer formats than
 * QuickJS uses, so ours are linked as qjs_* */
int printf(const char *, ...) __asm__("qjs_printf");
int fprintf(FILE *, const char *, ...);
int snprintf(char *, size_t, const char *, ...) __asm__("qjs_snprintf");
int vsnprintf(char *, size_t, const char *, va_list) __asm__("qjs_vsnprintf");
int putchar(int) __asm__("qjs_putchar");
int fputc(int, FILE *);
int putc(int, FILE *);
int fputs(const char *, FILE *);
int puts(const char *) __asm__("qjs_puts");
size_t fwrite(const void *, size_t, size_t, FILE *);
int fflush(FILE *);
