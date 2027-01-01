#ifndef NEBULA_UNISTD_H
#define NEBULA_UNISTD_H
#include <stddef.h>

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

void exit(int status) __attribute__((noreturn));
int  open(const char *path);                      /* read-only */

/* files can be changed below /home and /tmp only */
#define O_RDONLY 0x000
#define O_WRONLY 0x001
#define O_RDWR   0x002
#define O_CREAT  0x040
#define O_TRUNC  0x200
#define O_APPEND 0x400
struct stat   { unsigned size, is_dir; };
struct dirent { char name[64]; unsigned size, is_dir; };
int  open_flags(const char *path, int flags);
int  unlink(const char *path);
int  rmdir(const char *path);
int  mkdir(const char *path);
int  rename(const char *from, const char *to);
int  stat(const char *path, struct stat *out);
int  readdir(const char *path, unsigned index, struct dirent *out); /* 1, 0, -1 */
int  close(int fd);
int  pipe(int fds[2]);                            /* fds[0] reads, fds[1] writes */
int  dup2(int oldfd, int newfd);
int  read(int fd, void *buf, size_t n);
int  write(int fd, const void *buf, size_t n);    /* 1, 2 or a file */
int  lseek(int fd, int offset, int whence);
int  fork(void);
int  wait(int *status);
int  waitpid(int pid, int *status, int options);
int  execve(const char *path, char *const argv[], char *const envp[]);
int  chdir(const char *path);                     /* below /home and /tmp */
char *getcwd(char *out, size_t size);             /* NULL on failure */
int  getpid(void);
int  getppid(void);
void *sbrk(int increment);                        /* (void *)-1 on failure */

#endif
