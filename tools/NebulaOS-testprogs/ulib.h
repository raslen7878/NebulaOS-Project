typedef unsigned int u32;
static inline u32 sc(u32 n, u32 a, u32 b, u32 c)
{ u32 r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r; }
#define exit_(c)        ((void)sc(1, (u32)(c), 0, 0))
#define write_(p, n)    ((int)sc(4, 1, (u32)(p), (u32)(n)))
#define open_(p, f)     ((int)sc(5, (u32)(p), (u32)(f), 0))
#define close_(fd)      ((int)sc(6, (u32)(fd), 0, 0))
#define read_(fd, b, n) ((int)sc(3, (u32)(fd), (u32)(b), (u32)(n)))
#define lseek_(fd,o,w)  ((int)sc(19, (u32)(fd), (u32)(o), (u32)(w)))
#define fork_()         ((int)sc(2, 0, 0, 0))
#define wait_(p)        ((int)sc(7, (u32)(p), 0, 0))
#define getpid_()       ((int)sc(20, 0, 0, 0))
#define execve_(p,a,e)  ((int)sc(11, (u32)(p), (u32)(a), (u32)(e)))
static int fails;
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void puts_(const char *s) { write_(s, slen(s)); }
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int memeq(const char *a, const char *b, int n) { while (n--) if (*a++ != *b++) return 0; return 1; }
static void chk(int cond, const char *name)
{ if (cond) puts_("ok "); else { puts_("FAIL "); fails++; } puts_(name); puts_("\n"); }
#define PROG(...) \
    void c_main(u32 *sp); \
    __asm__(".globl _start\n_start:\n mov %esp,%eax\n and $-16,%esp\n sub $12,%esp\n push %eax\n call c_main\n"); \
    void c_main(u32 *sp) { (void)sp; __VA_ARGS__ ; exit_(fails); for (;;) ; }
static void putnum(int n)
{
    char t[12], o[13]; int k = 0, j = 0;
    if (n < 0) { o[j++] = '-'; n = -n; }
    if (n == 0) t[k++] = '0';
    while (n) { t[k++] = (char)('0' + n % 10); n /= 10; }
    while (k) o[j++] = t[--k];
    o[j] = 0; puts_(o);
}
static void delay(void) { for (volatile unsigned i = 0; i < 30000000u; i++) ; }
