#ifndef NEBULA_UNISTD_H
#define NEBULA_UNISTD_H
#include <stddef.h>

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

void exit(int status) __attribute__((noreturn));
int  open(const char *path);                      /* read-only for now */
int  close(int fd);
int  read(int fd, void *buf, size_t n);
int  write(int fd, const void *buf, size_t n);    /* fd 1 or 2 */
int  lseek(int fd, int offset, int whence);
int  fork(void);
int  wait(int *status);
int  waitpid(int pid, int *status, int options);
int  execve(const char *path, char *const argv[], char *const envp[]);
int  getpid(void);
int  getppid(void);
void *sbrk(int increment);                        /* (void *)-1 on failure */

#endif
