#ifndef NEBULA_SYSCALL64_H
#define NEBULA_SYSCALL64_H

/* int 0x80: rax = number, rdi, rsi, rdx = arguments, result in rax.
   Numbers are those of the 32-bit kernel. Shared with user programs. */
#define SYS_EXIT    1
#define SYS_FORK    2
#define SYS_WRITE   4
#define SYS_GETPID  20
#define SYS_BRK     45          /* returns the break, unchanged on failure */
#define SYS_GETPPID 64
#define SYS_WAITPID 114         /* pid or -1, int *status, options */
#define SYS_YIELD   158

#define WNOHANG     1
#define BRK_MAX     (16ull << 20)

/* user programs live here, in their own PML4 slot */
#define USER_BASE   0x0000400000000000ull
#define USER_END    (USER_BASE + (1ull << 39))

#endif
