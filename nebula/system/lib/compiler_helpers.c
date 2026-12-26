/*
 * Compiler helper stubs for 32-bit arithmetic builtins.
 *
 * These are required when building without libgcc and without standard
 * library startup files in a bare-metal environment.
 */

#include <stdint.h>

/* Shift and subtract: writing "a / b" here would call the helper itself. */
static unsigned long long udivmod64(unsigned long long a, unsigned long long b,
                                    unsigned long long *rem)
{
    unsigned long long q = 0, r = 0;
    int i;
    if (!b) __builtin_trap();
    for (i = 63; i >= 0; --i) {
        unsigned long long carry = r >> 63;
        r = (r << 1) | ((a >> i) & 1u);
        if (carry || r >= b) {
            r -= b;
            q |= 1ull << i;
        }
    }
    if (rem) *rem = r;
    return q;
}

unsigned long long __udivdi3(unsigned long long a, unsigned long long b)
{
    return udivmod64(a, b, 0);
}

unsigned long long __umoddi3(unsigned long long a, unsigned long long b)
{
    unsigned long long r;
    udivmod64(a, b, &r);
    return r;
}

long long __divdi3(long long a, long long b)
{
    unsigned long long ua = a < 0 ? 0ull - (unsigned long long)a : (unsigned long long)a;
    unsigned long long ub = b < 0 ? 0ull - (unsigned long long)b : (unsigned long long)b;
    unsigned long long q = udivmod64(ua, ub, 0);
    return (long long)((a < 0) != (b < 0) ? 0ull - q : q);
}

long long __moddi3(long long a, long long b)
{
    unsigned long long ua = a < 0 ? 0ull - (unsigned long long)a : (unsigned long long)a;
    unsigned long long ub = b < 0 ? 0ull - (unsigned long long)b : (unsigned long long)b;
    unsigned long long r;
    udivmod64(ua, ub, &r);
    return (long long)(a < 0 ? 0ull - r : r);
}

long long __aeabi_idivmod(long long a, long long b)
{
    (void)a;
    (void)b;
    return 0;
}
