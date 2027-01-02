/* The part of libm that the JavaScript engine needs, on the x87 FPU. */
#include <math.h>

#define X87_1(name, ins) \
    double name(double x) { double r; __asm__("fldl %1; " ins "; fstpl %0" : "=m"(r) : "m"(x)); return r; }
X87_1(fabs, "fabs")
X87_1(sqrt, "fsqrt")
X87_1(sin, "fsin")
X87_1(cos, "fcos")
X87_1(tan, "fptan; fstp %%st(0)")

/* round with a temporary rounding mode: 1 down, 2 up, 3 toward zero */
static double round_mode(double x, int mode)
{
    unsigned short old, cw;
    double r;
    __asm__ volatile("fnstcw %0" : "=m"(old));
    cw = (old & ~0x0C00) | (mode << 10);
    __asm__ volatile("fldcw %2; fldl %1; frndint; fstpl %0; fldcw %3"
                     : "=m"(r) : "m"(x), "m"(cw), "m"(old));
    return r;
}
double floor(double x) { return round_mode(x, 1); }
double ceil(double x)  { return round_mode(x, 2); }
double trunc(double x) { return round_mode(x, 3); }

double fmod(double x, double y)
{
    double r;
    __asm__ volatile("fldl %2; fldl %1; 1: fprem; fnstsw %%ax; testw $0x400, %%ax; "
                     "jnz 1b; fstpl %0; fstp %%st(0)"
                     : "=m"(r) : "m"(x), "m"(y) : "ax", "cc");
    return r;
}
double atan2(double y, double x)
{
    double r;
    __asm__("fldl %1; fldl %2; fpatan; fstpl %0" : "=m"(r) : "m"(y), "m"(x));
    return r;
}
double atan(double x) { return atan2(x, 1.0); }
double asin(double x) { return atan2(x, sqrt((1.0 - x) * (1.0 + x))); }
double acos(double x) { return atan2(sqrt((1.0 - x) * (1.0 + x)), x); }

/* k * log2(x) */
static double ylog2x(double k, double x)
{
    double r;
    __asm__("fldl %1; fldl %2; fyl2x; fstpl %0" : "=m"(r) : "m"(k), "m"(x));
    return r;
}
double log2(double x)  { return ylog2x(1.0, x); }
double log(double x)   { return ylog2x(0.69314718055994530942, x); }
double log10(double x) { return ylog2x(0.30102999566398119521, x); }

static double exp2_(double x)
{
    double r;
    if (isnan(x)) return x;
    if (x > 1100.0) return INFINITY;
    if (x < -1100.0) return 0.0;
    __asm__("fldl %1; fld %%st(0); frndint; fsubr %%st, %%st(1); fxch; f2xm1; "
            "fld1; faddp; fscale; fstp %%st(1); fstpl %0" : "=m"(r) : "m"(x));
    return r;
}
double exp(double x) { return exp2_(x * 1.4426950408889634074); }

double pow(double x, double y)
{
    double r;
    int neg = 0;
    if (y == 0.0) return 1.0;
    if (isnan(x) || isnan(y)) return NAN;
    if (y == trunc(y) && fabs(y) <= 64.0) {       /* exact for small powers */
        int n = (int)fabs(y);
        for (r = 1.0; n; n >>= 1, x *= x)
            if (n & 1) r *= x;
        return y < 0 ? 1.0 / r : r;
    }
    if (x < 0) {
        if (isfinite(y) && y != trunc(y)) return NAN;
        neg = isfinite(y) && fmod(y, 2.0) != 0.0;
        x = -x;
    }
    if (x == 0.0) r = y > 0 ? 0.0 : INFINITY;
    else if (isinf(x)) r = y > 0 ? INFINITY : 0.0;
    else if (isinf(y)) r = x == 1.0 ? NAN : (x > 1.0) == (y > 0) ? INFINITY : 0.0;
    else r = exp2_(ylog2x(y, x));
    return neg ? -r : r;
}
double cbrt(double x)
{
    if (x == 0.0 || !isfinite(x)) return x;
    return x < 0 ? -pow(-x, 1.0 / 3.0) : pow(x, 1.0 / 3.0);
}
