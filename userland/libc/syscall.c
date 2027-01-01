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

int gui_window(const char *t, int w, int h) { return sc(204, (int)t, w, h); }
int gui_wait(int win)                      { return sc(205, win, 0, 0); }
int gui_close(int win)                     { return sc(206, win, 0, 0); }
int gui_set_text(int win, int id, const char *t) { return sc(208, win, id, (int)t); }

/* same layout as ugui_spec_t in the kernel */
struct gui_spec { int type, x, y, w, h; char text[GUI_TEXT_MAX]; };

static int gui_add(int win, int type, const char *text, int x, int y, int w, int h)
{
    struct gui_spec s = { type, x, y, w, h, { 0 } };
    int i;
    for (i = 0; text[i] && i < GUI_TEXT_MAX - 1; i++)
        s.text[i] = text[i];
    return sc(207, win, (int)&s, 0);
}

int gui_label(int win, const char *t, int x, int y)  { return gui_add(win, 1, t, x, y, 0, 0); }
int gui_button(int win, const char *t, int x, int y, int w, int h) { return gui_add(win, 2, t, x, y, w, h); }
int gui_input(int win, int x, int y, int w, int h)   { return gui_add(win, 3, "", x, y, w, h); }
int gui_checkbox(int win, const char *t, int x, int y) { return gui_add(win, 4, t, x, y, 0, 0); }

int gui_get_text(int win, int id, char *out, int size)
{
    static char t[GUI_AREA_MAX];
    int i;
    if (size <= 0 || sc(209, win, id, (int)t) < 0)
        return -1;
    for (i = 0; i < size - 1 && t[i]; i++)
        out[i] = t[i];
    out[i] = 0;
    return i;
}

int gui_checked(int win, int id)            { return sc(209, win, id, 0); }
int gui_value(int win, int id)              { return sc(209, win, id, 0); }
int gui_set_value(int win, int id, int v)   { return sc(210, win, id, v); }
int gui_slider(int win, int x, int y, int w, int h)   { return gui_add(win, 5, "", x, y, w, h); }
int gui_progress(int win, int x, int y, int w, int h) { return gui_add(win, 6, "", x, y, w, h); }
int gui_textarea(int win, int x, int y, int w, int h) { return gui_add(win, 7, "", x, y, w, h); }
int gui_menu(int win, const char *spec)     { return gui_add(win, 8, spec, 0, 0, 0, 0); }

int gui_open(const char *title, const char *button)
{
    int win = gui_window(title, 300, 160);
    if (win >= 0 && gui_button(win, button, 80, 80, 140, 36) < 0) {
        gui_close(win);
        return -1;
    }
    return win;
}
