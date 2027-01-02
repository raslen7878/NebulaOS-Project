#pragma once
void qjs_assert_fail(const char *expr, const char *file, int line) __attribute__((noreturn));
#define assert(x) ((x) ? (void)0 : qjs_assert_fail(#x, __FILE__, __LINE__))
