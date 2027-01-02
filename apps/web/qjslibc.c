/* What QuickJS needs from a C library and jslibc.c/jsmath.c do not provide. */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "../../include/rtc.h"

extern void serial_write_line(const char *s);
extern unsigned int pit_get_ticks(void);
extern void *krealloc(void *ptr, unsigned int size);
extern void kfree(void *ptr);

int errno;

/* ---- strings ---- */
void *memchr(const void *s, int c, size_t n)
{
    const unsigned char *p = s;
    for (; n; --n, ++p)
        if (*p == (unsigned char)c) return (void *)p;
    return 0;
}
char *strchr(const char *s, int c)
{
    for (;; ++s) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return 0;
    }
}
char *strrchr(const char *s, int c)
{
    const char *r = 0;
    for (;; ++s) {
        if (*s == (char)c) r = s;
        if (!*s) return (char *)r;
    }
}

/* ---- memory: the runtime gets its own allocator, these only link ---- */
void *malloc(size_t n) { (void)n; return 0; }
size_t malloc_usable_size(void *p) { (void)p; return 0; }

/* ---- printf (integers and strings; QuickJS formats numbers itself) ---- */
struct out { char *s; size_t n, cap; };
static void put(struct out *o, char c)
{
    if (o->n + 1 < o->cap) o->s[o->n] = c;
    ++o->n;
}
int vsnprintf(char *s, size_t cap, const char *f, va_list ap)
{
    struct out o = { s, 0, cap };
    for (; *f; ++f) {
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0, width = 0, prec = -1, lng = 0;
        if (*f != '%') { put(&o, *f); continue; }
        for (++f;; ++f) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '+') plus = 1;
            else if (*f == ' ') space = 1;
            else if (*f == '#') alt = 1;
            else break;
        }
        if (*f == '*') {
            width = va_arg(ap, int); ++f;
            if (width < 0) { left = 1; width = -width; }
        } else while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
        if (*f == '.') {
            ++f; prec = 0;
            if (*f == '*') { prec = va_arg(ap, int); ++f; }
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + *f++ - '0';
        }
        while (*f == 'l' || *f == 'h' || *f == 'z' || *f == 't' || *f == 'j') {
            if (*f == 'l') ++lng;
            if (*f == 'j') lng = 2;
            ++f;
        }
        char tmp[32], pre[3];
        const char *body = tmp;
        int len = 0, npre = 0, zeros = 0, number = 0;
        if (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X' || *f == 'o' || *f == 'p') {
            unsigned long long v;
            unsigned base = *f == 'o' ? 8 : (*f == 'x' || *f == 'X' || *f == 'p') ? 16 : 10;
            const char *dig = *f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            if (*f == 'd' || *f == 'i') {
                long long d = lng >= 2 ? va_arg(ap, long long) : va_arg(ap, int);
                if (d < 0) { pre[npre++] = '-'; v = -(unsigned long long)d; }
                else { v = d; if (plus) pre[npre++] = '+'; else if (space) pre[npre++] = ' '; }
            } else if (*f == 'p') {
                v = (unsigned int)va_arg(ap, void *); alt = 1;
            } else {
                v = lng >= 2 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned int);
            }
            if (alt && base == 16) { pre[npre++] = '0'; pre[npre++] = *f == 'X' ? 'X' : 'x'; }
            int i = sizeof(tmp);
            while (v) { tmp[--i] = dig[v % base]; v /= base; }
            if (i == sizeof(tmp) && prec != 0) tmp[--i] = '0';
            body = tmp + i;
            len = sizeof(tmp) - i;
            if (prec > len) zeros = prec - len;
            number = prec < 0;
        } else if (*f == 'c') {
            tmp[0] = (char)va_arg(ap, int); len = 1;
        } else if (*f == 's') {
            body = va_arg(ap, const char *);
            if (!body) body = "(null)";
            while ((prec < 0 || len < prec) && body[len]) ++len;
        } else if (*f == '%') {
            tmp[0] = '%'; len = 1;
        } else {                              /* floating point: debug dumps only */
            if (*f == 'f' || *f == 'g' || *f == 'e') (void)va_arg(ap, double);
            tmp[0] = '?'; len = 1;
            if (!*f) --f;
        }
        int pad = width - npre - zeros - len;
        if (pad < 0) pad = 0;
        if (!left && zero && number) { zeros += pad; pad = 0; }
        if (!left) while (pad-- > 0) put(&o, ' ');
        for (int i = 0; i < npre; ++i) put(&o, pre[i]);
        while (zeros-- > 0) put(&o, '0');
        for (int i = 0; i < len; ++i) put(&o, body[i]);
        if (left) while (pad-- > 0) put(&o, ' ');
    }
    if (cap) s[o.n < cap ? o.n : cap - 1] = '\0';
    return (int)o.n;
}
int snprintf(char *s, size_t n, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int r = vsnprintf(s, n, f, ap);
    va_end(ap);
    return r;
}
/* stdout and stderr both go to the serial log */
static int log_line(const char *f, va_list ap)
{
    static char line[256];
    int r = vsnprintf(line, sizeof(line), f, ap);
    size_t n = strlen(line);
    if (n && line[n - 1] == '\n') line[n - 1] = '\0';
    serial_write_line(line);
    return r;
}
int printf(const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int r = log_line(f, ap);
    va_end(ap);
    return r;
}
int fprintf(FILE *fp, const char *f, ...)
{
    va_list ap;
    (void)fp;
    va_start(ap, f);
    int r = log_line(f, ap);
    va_end(ap);
    return r;
}
int putchar(int c) { return c; }
int fputc(int c, FILE *f) { (void)f; return c; }
int putc(int c, FILE *f) { (void)f; return c; }
int fputs(const char *s, FILE *f) { (void)f; (void)s; return 0; }
int puts(const char *s) { serial_write_line(s); return 0; }
size_t fwrite(const void *p, size_t a, size_t b, FILE *f) { (void)p; (void)a; (void)f; return b; }
int fflush(FILE *f) { (void)f; return 0; }

void qjs_assert_fail(const char *expr, const char *file, int line)
{
    char msg[160];
    snprintf(msg, sizeof(msg), "[qjs] assertion failed: %s (%s:%d)", expr, file, line);
    serial_write_line(msg);
    abort();
}

/* ---- time: CMOS clock (taken as UTC) plus the PIT for the milliseconds ---- */
static long long days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int era = y / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097LL + (long long)doe - 719468;
}
int gettimeofday(struct timeval *tv, void *tz)
{
    static long long base;
    static unsigned int base_ticks;
    (void)tz;
    if (!base) {
        rtc_time_t t;
        rtc_read(&t);
        base = days_from_civil(t.year, t.month, t.day) * 86400 +
               t.hour * 3600 + t.minute * 60 + t.second;
        base_ticks = pit_get_ticks();
    }
    unsigned int d = pit_get_ticks() - base_ticks;     /* 100 Hz */
    tv->tv_sec = base + d / 100;
    tv->tv_usec = (long)(d % 100) * 10000;
    return 0;
}
struct tm *localtime_r(const time_t *t, struct tm *tm)
{
    (void)t;
    memset(tm, 0, sizeof(*tm));                        /* no time zones: UTC */
    return tm;
}

/* ---- the math jsmath.c does not have ---- */
double round(double x)
{
    double r = trunc(x);
    if (fabs(x - r) >= 0.5) r += x < 0 ? -1.0 : 1.0;
    return r;
}
long lrint(double x)
{
    long r;
    __asm__ volatile("fldl %1; fistpl %0" : "=m"(r) : "m"(x));
    return r;
}
double fmin(double a, double b) { return isnan(a) ? b : isnan(b) || a < b ? a : b; }
double fmax(double a, double b) { return isnan(a) ? b : isnan(b) || a > b ? a : b; }
double hypot(double a, double b)
{
    a = fabs(a); b = fabs(b);
    if (isinf(a) || isinf(b)) return INFINITY;
    if (a < b) { double t = a; a = b; b = t; }
    if (a == 0) return b;
    b /= a;
    return a * sqrt(1 + b * b);
}
double expm1(double x)
{
    double y = x * 1.4426950408889634074, r;
    if (x == 0 || isnan(x)) return x;
    if (fabs(y) >= 1.0) return exp(x) - 1.0;
    __asm__ volatile("fldl %1; f2xm1; fstpl %0" : "=m"(r) : "m"(y));
    return r;
}
double log1p(double x)
{
    double k = 0.69314718055994530942, r;
    if (x == 0 || isnan(x)) return x;
    if (fabs(x) >= 0.29) return log(1.0 + x);
    __asm__ volatile("fldl %1; fldl %2; fyl2xp1; fstpl %0" : "=m"(r) : "m"(k), "m"(x));
    return r;
}
double sinh(double x)
{
    if (x == 0 || !isfinite(x)) return x;
    if (fabs(x) > 709.0) return __builtin_copysign(exp(fabs(x) - 0.69314718055994530942), x);
    double e = expm1(fabs(x));
    return __builtin_copysign(0.5 * (e + e / (e + 1.0)), x);
}
double cosh(double x)
{
    x = fabs(x);
    if (x > 709.0) return exp(x - 0.69314718055994530942);
    double e = exp(x);
    return 0.5 * (e + 1.0 / e);
}
double tanh(double x)
{
    if (x == 0 || isnan(x)) return x;
    if (fabs(x) > 22.0) return __builtin_copysign(1.0, x);
    double e = expm1(2.0 * fabs(x));
    return __builtin_copysign(e / (e + 2.0), x);
}
double asinh(double x)
{
    if (x == 0 || !isfinite(x)) return x;
    double a = fabs(x);
    double r = a > 1e8 ? log(a) + 0.69314718055994530942
                       : log1p(a + a * a / (1.0 + sqrt(1.0 + a * a)));
    return __builtin_copysign(r, x);
}
double acosh(double x)
{
    if (x < 1.0) return NAN;
    if (x > 1e8) return log(x) + 0.69314718055994530942;
    return log1p(x - 1.0 + sqrt((x - 1.0) * (x + 1.0)));
}
double atanh(double x)
{
    if (x == 0 || isnan(x)) return x;
    return 0.5 * log1p(2.0 * x / (1.0 - x));
}

/* ---- gcc also calls this one for QuickJS; lib/compiler_helpers.c has the
 * other 64 bit division helpers */
typedef unsigned long long u64;

u64 __udivmoddi4(u64 n, u64 d, u64 *rem)
{
    u64 q = 0, r = n;
    if (!(d >> 32)) {                      /* two hardware divisions */
        unsigned int dl = (unsigned int)d, hi = (unsigned int)(n >> 32);
        unsigned int qh = hi / dl, ql, rr = hi % dl;
        __asm__("divl %2" : "=a"(ql), "=d"(rr) : "rm"(dl), "a"((unsigned int)n), "d"(rr));
        q = (u64)qh << 32 | ql;
        r = rr;
    } else if (d <= n) {                   /* the quotient fits in 32 bits */
        int shift = __builtin_clzll(d) - __builtin_clzll(n);
        for (d <<= shift; shift >= 0; --shift, d >>= 1) {
            q <<= 1;
            if (r >= d) { r -= d; q |= 1; }
        }
    }
    if (rem) *rem = r;
    return q;
}
