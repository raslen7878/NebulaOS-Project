#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* output goes either to a caller buffer (snprintf) or to fd 1 (printf) */
typedef struct {
    char  *buf;
    size_t size, len;       /* len = bytes currently in buf */
    int    total, to_fd;
} out_t;

static void flush(out_t *o)
{
    size_t done = 0;
    while (done < o->len) {
        int n = write(1, o->buf + done, o->len - done);
        if (n <= 0) break;
        done += (size_t)n;
    }
    o->len = 0;
}

static void emit(out_t *o, char c)
{
    o->total++;
    if (o->to_fd) {
        o->buf[o->len++] = c;
        if (o->len == o->size) flush(o);
    } else if (o->len + 1 < o->size) {
        o->buf[o->len++] = c;
    }
}

static void field(out_t *o, const char *prefix, const char *s, int n, int width, int left, char pad)
{
    int plen = (int)strlen(prefix);
    int fill = width - n - plen;

    if (!left && pad == ' ') while (fill-- > 0) emit(o, ' ');
    while (*prefix) emit(o, *prefix++);
    if (!left && pad == '0') while (fill-- > 0) emit(o, '0');
    while (n--) emit(o, *s++);
    if (left) while (fill-- > 0) emit(o, ' ');
}

static void format(out_t *o, const char *fmt, va_list ap)
{
    for (; *fmt; fmt++) {
        char tmp[12], pad = ' ';
        const char *prefix = "", *digits = "0123456789abcdef";
        unsigned v, base = 10;
        int width = 0, left = 0, k = sizeof(tmp);

        if (*fmt != '%') { emit(o, *fmt); continue; }
        for (fmt++; *fmt == '-' || *fmt == '0'; fmt++) {
            if (*fmt == '-') left = 1; else pad = '0';
        }
        for (; *fmt >= '0' && *fmt <= '9'; fmt++)
            width = width * 10 + (*fmt - '0');
        if (left) pad = ' ';

        switch (*fmt) {
        case 'd': case 'i': {
            int d = va_arg(ap, int);
            v = d < 0 ? 0u - (unsigned)d : (unsigned)d;
            if (d < 0) prefix = "-";
            break;
        }
        case 'u': v = va_arg(ap, unsigned); break;
        case 'X': digits = "0123456789ABCDEF"; /* fall through */
        case 'x': v = va_arg(ap, unsigned); base = 16; break;
        case 'p': v = (unsigned)va_arg(ap, void *); base = 16; prefix = "0x"; break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            field(o, "", s, (int)strlen(s), width, left, ' ');
            continue;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);
            field(o, "", &c, 1, width, left, ' ');
            continue;
        }
        case '%': emit(o, '%'); continue;
        case '\0': return;
        default: emit(o, '%'); emit(o, *fmt); continue;
        }
        do { tmp[--k] = digits[v % base]; v /= base; } while (v);
        field(o, prefix, tmp + k, (int)sizeof(tmp) - k, width, left, pad);
    }
}

int vsnprintf(char *out, size_t size, const char *fmt, va_list ap)
{
    out_t o = { out, size, 0, 0, 0 };
    format(&o, fmt, ap);
    if (size) out[o.len] = 0;
    return o.total;
}

int snprintf(char *out, size_t size, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(out, size, fmt, ap);
    va_end(ap);
    return n;
}

int printf(const char *fmt, ...)
{
    char buf[256];
    out_t o = { buf, sizeof(buf), 0, 0, 1 };
    va_list ap;
    va_start(ap, fmt);
    format(&o, fmt, ap);
    va_end(ap);
    flush(&o);
    return o.total;
}

int putchar(int c)
{
    char ch = (char)c;
    return write(1, &ch, 1) == 1 ? (unsigned char)ch : -1;
}

int puts(const char *s) { return printf("%s\n", s) < 0 ? -1 : 0; }

int getchar(void)
{
    static char buf[128];
    static int len, pos;

    if (pos == len) {
        len = read(0, buf, sizeof(buf));
        pos = 0;
        if (len <= 0) {
            len = 0;
            return EOF;
        }
    }
    return (unsigned char)buf[pos++];
}

char *readline(char *out, int size)
{
    int c, n = 0;

    if (size <= 0)
        return NULL;
    while ((c = getchar()) != EOF && c != '\n')
        if (n < size - 1)
            out[n++] = (char)c;         /* the rest of a long line is dropped */
    out[n] = '\0';
    return c == EOF && !n ? NULL : out;
}
