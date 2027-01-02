/*
 *  First 64-bit user program. The argument picks what to try; process_test()
 *  knows the exit status each one should give.
 */
#include "../syscall.h"

typedef unsigned long u64;

static long sc(long n, long a, long b, long c)
{
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "memory");
    return r;
}

static void say(const char *s)
{
    long n = 0;

    while (s[n])
        n++;
    sc(SYS_WRITE, 1, (long)s, n);
}

static volatile u64 mine;                   /* .bss */
static volatile u64 seeded = 0x1234;        /* .data */
static const char *const greeting = "[user] hello from ring 3\r\n";

static int deep(int n)
{
    volatile char big[1024];

    big[0] = (char)n;
    return n ? deep(n + 1) + big[0] : 0;
}

int umain(u64 mode)
{
    long i;

    if (mode >= 100) {                      /* isolation */
        mine = mode;
        for (i = 0; i < 3000000; i++) {
            if (mine != mode)
                return 1;
            if (i % 100000 == 0)
                sc(SYS_YIELD, 0, 0, 0);
        }
        return (int)mode;
    }
    switch (mode) {
    case 0:
        say(greeting);
        if (mine || seeded != 0x1234 || sc(SYS_GETPID, 0, 0, 0) <= 0 ||
            sc(999, 0, 0, 0) != -1)
            return 1;
        return 42;
    case 1:
        *(volatile u64 *)0x100000 = 0;
        break;
    case 2:
        __asm__ volatile("cli");
        break;
    case 3:
        if (sc(SYS_WRITE, 1, 0x100000, 8) != -1 ||      /* kernel */
            sc(SYS_WRITE, 1, 0, 8) != -1 ||
            sc(SYS_WRITE, 1, (long)&mine, -1) != -1 ||  /* wraps */
            sc(SYS_WRITE, 1, USER_END - 4, 8) != -1)
            return 1;
        return 7;
    case 4:
        *(volatile u64 *)0 = 0;
        break;
    case 5:
        *(volatile char *)(u64)umain = 0;
        break;
    case 6:
        return deep(1);
    case 7:
        __asm__ volatile("int $48");
        break;
    }
    return 0;                               /* should have been killed */
}
