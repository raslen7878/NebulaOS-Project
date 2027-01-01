#include <unistd.h>
#include <gui.h>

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
int  open_flags(const char *path, int fl) { return sc(5, (int)path, fl, 0); }
int  unlink(const char *p)             { return sc(10, (int)p, 0, 0); }
int  rmdir(const char *p)              { return sc(40, (int)p, 0, 0); }
int  mkdir(const char *p)              { return sc(200, (int)p, 0, 0); }
int  rename(const char *a, const char *b) { return sc(201, (int)a, (int)b, 0); }
int  stat(const char *p, struct stat *o)  { return sc(202, (int)p, (int)o, 0); }
int  readdir(const char *p, unsigned i, struct dirent *o) { return sc(203, (int)p, (int)i, (int)o); }
int  pipe(int fds[2])                  { return sc(42, (int)fds, 0, 0); }
int  dup2(int a, int b)                { return sc(63, a, b, 0); }
int  close(int fd)                     { return sc(6, fd, 0, 0); }
int  execve(const char *p, char *const a[], char *const e[]) { return sc(11, (int)p, (int)a, (int)e); }
int  lseek(int fd, int off, int wh)    { return sc(19, fd, off, wh); }
int  chdir(const char *p)              { return sc(12, (int)p, 0, 0); }
char *getcwd(char *o, size_t n)        { return sc(183, (int)o, (int)n, 0) < 0 ? 0 : o; }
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

int gui_open(const char *t, const char *b) { return sc(204, (int)t, (int)b, 0); }
int gui_wait(int win)                      { return sc(205, win, 0, 0); }
int gui_close(int win)                     { return sc(206, win, 0, 0); }
