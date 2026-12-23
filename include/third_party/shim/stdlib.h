#ifndef SHIM_STDLIB_H
#define SHIM_STDLIB_H
#include <stddef.h>
static inline int abs(int x) { return x < 0 ? -x : x; }
#endif
