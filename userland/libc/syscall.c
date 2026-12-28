#include <unistd.h>

/* int 0x80: eax = number, ebx/ecx/edx/esi = arguments */
static int sc(int n, int a, int b, int c)
{
    int r;
    __asm__ volatile("int $0x80" : "=a"(r)
                     : "a"(n), "b"(a), "c"(b), "d"(c), "S"(0) : "memory");
    return r;
}

void exit(int status)                  { sc(1, status, 0, 0); for (;;) ; }
int  fork(void)                        { return sc(2, 0, 0, 0); }
int  read(int fd, void *b, size_t n)   { return sc(3, fd, (int)b, (int)n); }
int  write(int fd, const void *b, size_t n) { return sc(4, fd, (int)b, (int)n); }
int  open(const char *path)            { return sc(5, (int)path, 0, 0); }
int  close(int fd)                     { return sc(6, fd, 0, 0); }
int  execve(const char *p, char *const a[], char *const e[]) { return sc(11, (int)p, (int)a, (int)e); }
int  lseek(int fd, int off, int wh)    { return sc(19, fd, off, wh); }
int  getpid(void)                      { return sc(20, 0, 0, 0); }
int  getppid(void)                     { return sc(64, 0, 0, 0); }
int  waitpid(int pid, int *st, int op) { return sc(114, pid, (int)st, op); }
int  wait(int *st)                     { return waitpid(-1, st, 0); }

void *sbrk(int inc)
{
    unsigned old = (unsigned)sc(45, 0, 0, 0);
    unsigned want = old + (unsigned)inc;

    if (inc == 0)
        return (void *)old;
    if ((unsigned)sc(45, (int)want, 0, 0) != want)
        return (void *)-1;
    return (void *)old;
}
