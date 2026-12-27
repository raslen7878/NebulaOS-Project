/*
 * 64-bit division helpers (we build without libgcc).
 * They must never use / or % on 64-bit values: the compiler would turn that
 * back into a call to these same functions and recurse until the stack dies.
 */
#include <stdint.h>

static unsigned long long udivmod(unsigned long long n, unsigned long long d,
                                  unsigned long long *rem)
{
    unsigned long long q = 0, r = 0;
    int i;
    if (d) {
        for (i = 63; i >= 0; --i) {       /* shift and subtract */
            r = (r << 1) | ((n >> i) & 1u);
            if (r >= d) {
                r -= d;
                q |= 1ull << i;
            }
        }
    }
    if (rem)
        *rem = r;
    return q;
}

static unsigned long long magnitude(long long v)
{
    return v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v;
}

unsigned long long __udivdi3(unsigned long long a, unsigned long long b)
{
    return udivmod(a, b, 0);
}

unsigned long long __umoddi3(unsigned long long a, unsigned long long b)
{
    unsigned long long r;
    udivmod(a, b, &r);
    return r;
}

long long __divdi3(long long a, long long b)
{
    unsigned long long q = udivmod(magnitude(a), magnitude(b), 0);
    return (long long)((a < 0) != (b < 0) ? 0ull - q : q);
}

long long __moddi3(long long a, long long b)
{
    unsigned long long r;
    udivmod(magnitude(a), magnitude(b), &r);
    return (long long)(a < 0 ? 0ull - r : r);
}
