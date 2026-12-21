/* Minimal <string.h> for stb_image: memcpy and memset are defined right here
 * (rep movsb / stosb), so image.o does not depend on the rest of the kernel. */
#ifndef SHIM_STRING_H
#define SHIM_STRING_H
#include <stddef.h>

static inline void *memcpy(void *dst, const void *src, size_t n)
{
    void *ret = dst;
    __asm__ volatile ("rep movsb" : "+D"(dst), "+S"(src), "+c"(n) : : "memory");
    return ret;
}

static inline void *memset(void *dst, int c, size_t n)
{
    void *ret = dst;
    __asm__ volatile ("rep stosb" : "+D"(dst), "+c"(n) : "a"(c) : "memory");
    return ret;
}

static inline int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    while (n--) {
        if (*x != *y)
            return *x - *y;
        ++x; ++y;
    }
    return 0;
}

static inline size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        ++n;
    return n;
}
#endif
