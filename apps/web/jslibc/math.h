#ifndef JS_MATH_H
#define JS_MATH_H
#define NAN (__builtin_nanf(""))
#define INFINITY (__builtin_inff())
#define HUGE_VAL (__builtin_huge_val())
#define FP_NAN 0
#define FP_INFINITE 1
#define FP_ZERO 2
#define FP_SUBNORMAL 3
#define FP_NORMAL 4
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
#define fpclassify(x) __builtin_fpclassify(FP_NAN, FP_INFINITE, FP_NORMAL, FP_SUBNORMAL, FP_ZERO, x)
double fabs(double), floor(double), ceil(double), trunc(double), sqrt(double),
       cbrt(double), fmod(double, double), pow(double, double), exp(double),
       log(double), log2(double), log10(double), sin(double), cos(double),
       tan(double), asin(double), acos(double), atan(double), atan2(double, double);
#endif
