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

/* a private copy of memory for each child, and exit statuses come back */
static int forks(void)
{
    long pid, self = sc(SYS_GETPID, 0, 0, 0), kids[4];
    int status = -1, i;

    mine = 5;
    for (i = 0; i < 4; i++) {
        kids[i] = sc(SYS_FORK, 0, 0, 0);
        if (kids[i] == 0) {
            if (mine != 5 || sc(SYS_GETPPID, 0, 0, 0) != self)
                sc(SYS_EXIT, 99, 0, 0);
            mine = 100 + i;                 /* only this child sees it */
            sc(SYS_YIELD, 0, 0, 0);
            if (mine != (u64)(100 + i))
                sc(SYS_EXIT, 98, 0, 0);
            if (i == 3)
                *(volatile u64 *)0 = 0;     /* the parent learns of it */
            sc(SYS_EXIT, 10 + i, 0, 0);
        }
        if (kids[i] < 0)
            return 1;
    }
    for (i = 0; i < 4; i++) {
        pid = sc(SYS_WAITPID, kids[i], (long)&status, 0);
        if (pid != kids[i] || status != (i == 3 ? 128 + 14 : 10 + i))
            return 2;
    }
    if (mine != 5 || sc(SYS_WAITPID, -1, 0, 0) != -1 ||
        sc(SYS_WAITPID, -1, 0x100000, 0) != -1)
        return 3;

    pid = sc(SYS_FORK, 0, 0, 0);            /* WNOHANG, then wait */
    if (pid == 0) {
        for (i = 0; i < 20; i++)
            sc(SYS_YIELD, 0, 0, 0);
        sc(SYS_EXIT, 6, 0, 0);
    }
    if (sc(SYS_WAITPID, pid, (long)&status, WNOHANG) != 0 ||
        sc(SYS_WAITPID, -1, (long)&status, 0) != pid || status != 6)
        return 4;
    return 55;
}

/* leaves children behind, some running, some already exited */
static int orphans(void)
{
    int i, k;

    for (i = 0; i < 6; i++)
        if (sc(SYS_FORK, 0, 0, 0) == 0) {
            for (k = 0; k < i; k++)
                sc(SYS_YIELD, 0, 0, 0);
            sc(SYS_EXIT, 0, 0, 0);
        }
    sc(SYS_YIELD, 0, 0, 0);
    sc(SYS_YIELD, 0, 0, 0);
    return 8;
}

static long brk(u64 to)
{
    return sc(SYS_BRK, (long)to, 0, 0);
}

static int heap(void)
{
    u64 base = (u64)brk(0), i;
    volatile unsigned char *p = (unsigned char *)base;
    long pid;
    int status = -1;

    if (base <= USER_BASE || (u64)brk(base + 100000) != base + 100000)
        return 1;
    for (i = 0; i < 100000; i++) {
        if (p[i])                           /* new pages are zero */
            return 2;
        p[i] = (unsigned char)i;
    }
    if ((u64)brk(base - 1) != base + 100000 ||          /* refused */
        (u64)brk(base + BRK_MAX + 1) != base + 100000)
        return 3;
    pid = sc(SYS_FORK, 0, 0, 0);            /* the child gets the heap too */
    if (pid == 0) {
        if (p[99999] != (unsigned char)99999 || (u64)brk(0) != base + 100000)
            sc(SYS_EXIT, 1, 0, 0);
        p[0] = 200;
        sc(SYS_EXIT, 0, 0, 0);
    }
    if (sc(SYS_WAITPID, pid, (long)&status, 0) != pid || status || p[0])
        return 4;
    if ((u64)brk(base) != base)
        return 5;
    if ((u64)brk(base + 10) != base + 10 || p[0])       /* fresh again */
        return 6;
    brk(base);
    p[0] = 1;                               /* given back: this must fault */
    return 7;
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
    case 8:
        return forks();
    case 9:
        return orphans();
    case 10:
        return heap();
    }
    return 0;                               /* should have been killed */
}
