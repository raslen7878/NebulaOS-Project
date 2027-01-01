/*
 *  NebulaOS Syscalls
 *
 *  واجهة النظام - System Call Interface
 *  مستخرج من linux/arch/x86/entry/syscalls/syscall_32.tbl + linux/kernel/sys.c
 */

#include "../include/user_gui.h"
#include "../include/sys/syscall.h"
#include "../include/system.h"
#include "../include/fs.h"
#include "../include/vgacon.h"
#include "../include/sched/scheduler.h"
#include "../include/process.h"
#include "../include/ipc.h"
#include "../include/paging.h"
#include "../include/process_ext.h"
#include "../include/serial.h"
#include "../include/user_files.h"
#include "../include/user_console.h"
#include "../include/user_exec.h"
#ifndef SYS_dup2
#define SYS_dup2   63
#endif
#ifndef SYS_chdir
#define SYS_chdir  12
#define SYS_getcwd 183
#endif
#include "../include/uaccess.h"
#include "../include/vmm.h"
#include "../include/string.h"

#ifndef NULL
#define NULL ((void*)0)
#endif

/* ============================================================
   Syscall Numbers (من syscall_32.tbl)
   ============================================================ */
#define SYS_exit        1
#define SYS_fork        2
#define SYS_read        3
#define SYS_write       4
#define SYS_open        5
#define SYS_close       6
#define SYS_unlink      10
#define SYS_rmdir       40
/* NebulaOS numbers: Linux's 38 and 39 are taken by semop and semctl here */
#define SYS_mkdir       200
#define SYS_rename      201
#define SYS_stat        202
#define SYS_readdir     203
#define SYS_gui_open    204
#define SYS_gui_wait    205
#define SYS_gui_close   206
#define SYS_gui_add     207
#define SYS_gui_set     208
#define SYS_gui_get     209
#define SYS_gui_value   210
#define SYS_getpid      20
#define SYS_lseek       19
#define SYS_getppid     64
#define SYS_wait        7
#define SYS_waitpid     114
#define SYS_execve      11
#define SYS_pipe        42
#define SYS_shmget      29
#define SYS_shmat       30
#define SYS_shmdt       31
#define SYS_shmctl      32
#define SYS_msgget      33
#define SYS_msgsnd      34
#define SYS_msgrcv      35
#define SYS_msgctl      36
#define SYS_semget      37
#define SYS_semop       38
#define SYS_semctl      39
#define SYS_time        13
#define SYS_gettimeofday 78
#define SYS_brk         45
#define SYS_uname       122

/* ============================================================
   Syscall Handler
   ============================================================ */
typedef int (*syscall_fn_t)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

static syscall_fn_t syscall_table[MAX_SYSCALLS];

/* ============================================================
   Implementation Functions
   ============================================================ */

/* ============================================================
   Pointers coming from ring 3 are never trusted: the page tables of the
   calling process are checked before the kernel touches them.
   ============================================================ */
static int caller_is_user(void)
{
    return g_current_process >= 0 && g_current_process < MAX_PROCESSES &&
           g_processes[g_current_process].is_user_process;
}

static int user_buf_ok(uint32_t ptr, uint32_t len, int write)
{
    if (!caller_is_user())
        return 1;       /* kernel callers pass kernel pointers */
    return paging_user_range_ok(paging_current_directory(), ptr, len, write);
}

#define USER_READ_MAX  4096u
#define USER_WRITE_MAX 4096u    /* per call, so one syscall cannot hog the CPU */

/* SYS_write - كتابة إلى stdout */
static int sys_write(uint32_t fd, uint32_t buf, uint32_t count, uint32_t a3, uint32_t a4)
{
    (void)a3; (void)a4;

    if (caller_is_user() &&
        ufile_kind(g_current_process, (int)fd) == UFILE_KIND_PIPE_WRITE) {
        /* sleeps while the pipe is full, so no static buffer here */
        char part[128];
        uint32_t done = 0, n;
        if (count > USER_WRITE_MAX)
            count = USER_WRITE_MAX;
        if (!user_buf_ok(buf, count, 0))
            return -1;
        while (done < count) {
            int room = ufile_pipe_wait(g_current_process, (int)fd);
            if (room < 0)
                return done ? (int)done : -1;       /* nobody reads any more */
            n = count - done;
            if (n > sizeof(part))
                n = sizeof(part);
            if (n > (uint32_t)room)
                n = (uint32_t)room;
            if (copy_from_user(part, buf + done, n) < 0)
                return -1;
            done += ufile_pipe_put(g_current_process, (int)fd, part, n);
        }
        return (int)done;
    }
    if (fd >= UFILE_FIRST_FD ||             /* a file opened for writing, */
        (caller_is_user() &&                /* or stdout/stderr redirected */
         ufile_kind(g_current_process, (int)fd) != UFILE_KIND_NONE)) {
        static char fbuf[USER_WRITE_MAX];
        if (!caller_is_user())
            return -1;
        if (count > USER_WRITE_MAX)
            count = USER_WRITE_MAX;
        if (!user_buf_ok(buf, count, 0) || copy_from_user(fbuf, buf, count) < 0)
            return -1;
        return ufile_write(g_current_process, (int)fd, fbuf, count);
    }
    if (fd != 1 && fd != 2)
        return -1;  /* fd غير معروف */

    if (!caller_is_user())
        return vgacon_write((const char *)(uintptr_t)buf, count);

    if (count > USER_WRITE_MAX)
        count = USER_WRITE_MAX;
    if (!user_buf_ok(buf, count, 0))
        return -1;

    /* user output goes to serial (the framebuffer GUI hides VGA text) and VGA */
    {
        char chunk[129];
        uint32_t done = 0;
        while (done < count) {
            uint32_t n = count - done;
            uint32_t i;
            if (n > 128u)
                n = 128u;
            (void)i;
            if (copy_from_user(chunk, buf + done, n) < 0)
                return done ? (int)done : -1;
            chunk[n] = '\0';
            serial_write(chunk);
            if (uconsole_is(g_current_process))
                uconsole_write(chunk, n);       /* GUI terminal reads it from the ring */
            else
                vgacon_write(chunk, n);
            done += n;
        }
    }
    return (int)count;
}

/* SYS_read - fd 0 is stdin (no input yet, returns 0); fd >= 3 are files opened with SYS_open */
static int sys_read(uint32_t fd, uint32_t buf, uint32_t count, uint32_t a3, uint32_t a4)
{
    (void)a3; (void)a4;

    if (caller_is_user() &&
        ufile_kind(g_current_process, (int)fd) == UFILE_KIND_PIPE_READ) {
        char part[128];
        uint32_t n;
        if (!count)
            return 0;
        if (count > sizeof(part))
            count = sizeof(part);
        if (!user_buf_ok(buf, count, 1))
            return -1;
        if (ufile_pipe_wait(g_current_process, (int)fd) <= 0)
            return 0;                       /* every writer has closed */
        n = ufile_pipe_get(g_current_process, (int)fd, part, count);
        return n && copy_to_user(buf, part, n) < 0 ? -1 : (int)n;
    }
    if (fd == 0 && ufile_kind(g_current_process, 0) == UFILE_KIND_NONE) {
        /* keyboard: only programs started from the GUI terminal have one,
           the others see end of input */
        static char line[128];
        uint32_t n;
        if (!caller_is_user() || !uconsole_is(g_current_process) || !count)
            return 0;
        if (count > sizeof(line))
            count = sizeof(line);
        if (!user_buf_ok(buf, count, 1))
            return -1;
        n = uconsole_input_read(g_current_process, line, count);
        if (n && copy_to_user(buf, line, n) < 0)
            return -1;
        return (int)n;
    }
    if (fd < UFILE_FIRST_FD && ufile_kind(g_current_process, (int)fd) == UFILE_KIND_NONE)
        return 0;
    if (!caller_is_user())
        return -1;
    if (count > USER_READ_MAX)
        count = USER_READ_MAX;
    if (!user_buf_ok(buf, count, 1))
        return -1;
    {
        /* read into a kernel buffer, then copy out: the file system must never
           write into user memory itself (SMAP).  Syscalls run with IF=0, so one
           static buffer is safe. */
        static char kbuf[USER_READ_MAX];
        int n = ufile_read(g_current_process, (int)fd, kbuf, count);
        if (n > 0 && copy_to_user(buf, kbuf, (uint32_t)n) < 0)
            return -1;
        return n;
    }
}

/* copy a path argument of a user program into the kernel, made absolute */
static int user_path(char *out, uint32_t path)
{
    char raw[UFILE_PATH_MAX];
    return caller_is_user() &&
           user_copy_string(raw, sizeof(raw), path) > 0 &&
           ufile_resolve(g_current_process, raw, out) == 0;
}

static int sys_chdir(uint32_t path, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    char p[UFILE_PATH_MAX];
    (void)a1; (void)a2; (void)a3; (void)a4;
    return user_path(p, path) ? ufile_chdir(g_current_process, p) : -1;
}

/* returns the length of the path, or -1 if the buffer is too small */
static int sys_getcwd(uint32_t out, uint32_t size, uint32_t a2, uint32_t a3, uint32_t a4)
{
    const char *cwd;
    uint32_t n;
    (void)a2; (void)a3; (void)a4;
    if (!caller_is_user())
        return -1;
    cwd = ufile_cwd(g_current_process);
    n = strlen(cwd) + 1u;
    if (n > size || !user_buf_ok(out, n, 1) || copy_to_user(out, cwd, n) < 0)
        return -1;
    return (int)(n - 1u);
}

/* SYS_open - open(path, flags, mode): read-only for now (O_RDONLY = 0), absolute paths */
static int sys_open(uint32_t path, uint32_t flags, uint32_t mode, uint32_t a3, uint32_t a4)
{
    char kpath[UFILE_PATH_MAX];

    (void)mode; (void)a3; (void)a4;
    if (!caller_is_user())
        return -1;
    if (!user_path(kpath, path))
        return -1;
    return ufile_open(g_current_process, kpath, flags);
}

static int sys_gui_open(uint32_t title, uint32_t w, uint32_t h, uint32_t a3, uint32_t a4)
{
    char t[UGUI_TEXT_MAX];
    (void)a3; (void)a4;
    if (!caller_is_user() || user_copy_string(t, sizeof(t), title) <= 0)
        return -1;
    return ugui_open(g_current_process, t, (int)w, (int)h);
}

static int sys_gui_add(uint32_t handle, uint32_t spec, uint32_t a2, uint32_t a3, uint32_t a4)
{
    ugui_spec_t s;
    (void)a2; (void)a3; (void)a4;
    if (!caller_is_user() || !user_buf_ok(spec, sizeof(s), 0) ||
        copy_from_user(&s, spec, sizeof(s)) < 0)
        return -1;
    return ugui_add(g_current_process, (int)handle, &s);
}

static int sys_gui_set(uint32_t handle, uint32_t id, uint32_t text, uint32_t a3, uint32_t a4)
{
    static char t[UGUI_AREA_MAX];       /* syscalls run with interrupts off */
    (void)a3; (void)a4;
    /* an empty string is a valid text */
    if (!caller_is_user() || user_copy_string(t, sizeof(t), text) < 0)
        return -1;
    return ugui_set(g_current_process, (int)handle, (int)id, t);
}

static int sys_gui_get(uint32_t handle, uint32_t id, uint32_t out, uint32_t a3, uint32_t a4)
{
    const char *t;
    uint32_t len;
    int n;
    (void)a3; (void)a4;
    if (!caller_is_user())
        return -1;
    n = ugui_get(g_current_process, (int)handle, (int)id, &t);
    if (n < 0 || !out)                  /* out = 0: only the value */
        return n;
    len = (uint32_t)strlen(t) + 1u;
    if (!user_buf_ok(out, len, 1) || copy_to_user(out, t, len) < 0)
        return -1;
    return n;
}

static int sys_gui_value(uint32_t handle, uint32_t id, uint32_t value, uint32_t a3, uint32_t a4)
{
    (void)a3; (void)a4;
    return caller_is_user()
        ? ugui_set_value(g_current_process, (int)handle, (int)id, (int)value) : -1;
}

static int sys_gui_wait(uint32_t handle, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    return caller_is_user() ? ugui_wait(g_current_process, (int)handle) : -1;
}

static int sys_gui_close(uint32_t handle, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    return caller_is_user() ? ugui_close(g_current_process, (int)handle) : -1;
}


#define PATH_CALL(name, op)                                                   \
static int name(uint32_t path, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) \
{                                                                             \
    char p[UFILE_PATH_MAX];                                                   \
    (void)a1; (void)a2; (void)a3; (void)a4;                                   \
    return user_path(p, path) ? op(p) : -1;                                   \
}
PATH_CALL(sys_unlink, ufile_unlink)
PATH_CALL(sys_rmdir, ufile_rmdir)
PATH_CALL(sys_mkdir, ufile_mkdir)

static int sys_rename(uint32_t from, uint32_t to, uint32_t a2, uint32_t a3, uint32_t a4)
{
    char a[UFILE_PATH_MAX], b[UFILE_PATH_MAX];
    (void)a2; (void)a3; (void)a4;
    return user_path(a, from) && user_path(b, to) ? ufile_rename(a, b) : -1;
}

static int sys_stat(uint32_t path, uint32_t out, uint32_t a2, uint32_t a3, uint32_t a4)
{
    char p[UFILE_PATH_MAX];
    ufile_stat_t st;
    (void)a2; (void)a3; (void)a4;
    if (!user_path(p, path) || !user_buf_ok(out, sizeof(st), 1) ||
        ufile_stat(p, &st) < 0)
        return -1;
    return copy_to_user(out, &st, sizeof(st)) < 0 ? -1 : 0;
}

static int sys_readdir(uint32_t path, uint32_t index, uint32_t out, uint32_t a3, uint32_t a4)
{
    char p[UFILE_PATH_MAX];
    ufile_dirent_t e;
    int n;
    (void)a3; (void)a4;
    if (!user_path(p, path) || !user_buf_ok(out, sizeof(e), 1))
        return -1;
    n = ufile_readdir(p, index, &e);
    if (n == 1 && copy_to_user(out, &e, sizeof(e)) < 0)
        return -1;
    return n;
}

static int sys_dup2(uint32_t oldfd, uint32_t newfd, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a2; (void)a3; (void)a4;
    return caller_is_user() ?
           ufile_dup2(g_current_process, (int)oldfd, (int)newfd) : -1;
}

/* SYS_close */
static int sys_close(uint32_t fd, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    if (!caller_is_user())
        return -1;
    return ufile_close(g_current_process, (int)fd);
}

/* SYS_lseek - lseek(fd, offset, whence) */
static int sys_lseek(uint32_t fd, uint32_t offset, uint32_t whence, uint32_t a3, uint32_t a4)
{
    (void)a3; (void)a4;
    if (!caller_is_user())
        return -1;
    return ufile_lseek(g_current_process, (int)fd, (int)offset, (int)whence);
}

/* SYS_exit - إنهاء عملية */
static int sys_exit(uint32_t status, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    process_exit((int)status);
    return 0;
}

/* SYS_getpid - الحصول على PID */
static int sys_getpid(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a0; (void)a1; (void)a2; (void)a3; (void)a4;
    return process_getpid();
}

/* SYS_fork - إنشاء عملية ابن */
static int sys_fork(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a0; (void)a1; (void)a2; (void)a3; (void)a4;
    return process_fork();
}

/* SYS_getppid - الحصول على PPID */
static int sys_getppid(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a0; (void)a1; (void)a2; (void)a3; (void)a4;
    return process_getppid();
}

/* SYS_wait - انتظار العمليات الأبناء */
static int sys_wait(uint32_t status_ptr, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    int status = 0;
    int pid;
    (void)a1; (void)a2; (void)a3; (void)a4;
    if (status_ptr && !user_buf_ok(status_ptr, sizeof(int), 1))
        return -1;
    pid = process_wait_status(-1, &status, 0);
    if (pid > 0 && status_ptr)
        (void)copy_to_user(status_ptr, &status, sizeof(status));
    return pid;     /* PID of the child, -1 when there is none */
}

/* SYS_waitpid - waitpid(pid, &status, options); pid -1 = any child */
static int sys_waitpid(uint32_t pid, uint32_t status_ptr, uint32_t options, uint32_t a3, uint32_t a4)
{
    int status = 0;
    int r;
    (void)a3; (void)a4;
    if (status_ptr && !user_buf_ok(status_ptr, sizeof(int), 1))
        return -1;
    r = process_wait_status((int)pid, &status, (int)options);
    if (r > 0 && status_ptr)
        (void)copy_to_user(status_ptr, &status, sizeof(status));
    return r;
}

/* SYS_execve - تنفيذ برنامج جديد */
static int sys_execve(uint32_t filename, uint32_t argv, uint32_t envp, uint32_t a3, uint32_t a4)
{
    (void)a3; (void)a4;
    if (caller_is_user())
        return user_exec(filename, argv, envp);     /* ELF file, ring 3 */
    return process_execve((const char *)(uintptr_t)filename, (char *const *)(uintptr_t)argv, (char *const *)(uintptr_t)envp);
}

/* SYS_pipe - إنشاء pipe */
static int sys_pipe(uint32_t pipefd_ptr, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    if (caller_is_user()) {    /* per-process descriptors, closed on exit */
        int fds[2];
        if (!user_buf_ok(pipefd_ptr, sizeof(fds), 1) ||
            ufile_pipe(g_current_process, fds) < 0)
            return -1;
        return copy_to_user(pipefd_ptr, fds, sizeof(fds)) < 0 ? -1 : 0;
    }
    if (!user_buf_ok(pipefd_ptr, 2 * sizeof(int), 1))
        return -1;
    return ipc_pipe((int *)(uintptr_t)pipefd_ptr);
}

/* SYS_shmget - إنشاء أو الحصول على shared memory segment */
static int sys_shmget(uint32_t key, uint32_t size, uint32_t shmflg, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a3; (void)a4;
    return ipc_shmget(key, size, shmflg);
}

/* SYS_shmat - ربط shared memory segment */
static int sys_shmat(uint32_t shmid, uint32_t shmaddr, uint32_t shmflg, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a3; (void)a4;
    return (int)(intptr_t)ipc_shmat(shmid, (const void *)(uintptr_t)shmaddr, shmflg);
}

/* SYS_shmdt - إلغاء ربط shared memory segment */
static int sys_shmdt(uint32_t shmaddr, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a1; (void)a2; (void)a3; (void)a4;
    return ipc_shmdt((const void *)(uintptr_t)shmaddr);
}

/* SYS_shmctl - التحكم في shared memory segment */
static int sys_shmctl(uint32_t shmid, uint32_t cmd, uint32_t buf, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a3; (void)a4;
    return ipc_shmctl(shmid, cmd, (void *)(uintptr_t)buf);
}

/* SYS_msgget - إنشاء أو الحصول على message queue */
static int sys_msgget(uint32_t key, uint32_t msgflg, uint32_t a2, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a2; (void)a3; (void)a4;
    return ipc_msgget(key, msgflg);
}

/* SYS_msgsnd - إرسال رسالة */
static int sys_msgsnd(uint32_t msqid, uint32_t msgp, uint32_t msgsz, uint32_t msgflg, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a4;
    return ipc_msgsnd(msqid, (const void *)(uintptr_t)msgp, msgsz, msgflg);
}

/* SYS_msgrcv - استقبال رسالة */
static int sys_msgrcv(uint32_t msqid, uint32_t msgp, uint32_t msgsz, uint32_t msgtyp, uint32_t msgflg)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    return ipc_msgrcv(msqid, (void *)(uintptr_t)msgp, msgsz, (long)msgtyp, msgflg);
}

/* SYS_msgctl - التحكم في message queue */
static int sys_msgctl(uint32_t msqid, uint32_t cmd, uint32_t buf, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a3; (void)a4;
    return ipc_msgctl(msqid, cmd, (void *)(uintptr_t)buf);
}

/* SYS_semget - إنشاء أو الحصول على semaphore */
static int sys_semget(uint32_t key, uint32_t nsems, uint32_t semflg, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a3; (void)a4;
    return ipc_semget(key, nsems, semflg);
}

/* SYS_semop - عمليات semaphore */
static int sys_semop(uint32_t semid, uint32_t sops, uint32_t nsops, uint32_t a3, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a3; (void)a4;
    return ipc_semop(semid, (void *)(uintptr_t)sops, nsops);
}

/* SYS_semctl - التحكم في semaphore */
static int sys_semctl(uint32_t semid, uint32_t semnum, uint32_t cmd, uint32_t arg, uint32_t a4)
{
    if (caller_is_user())
        return -1;     /* pointer arguments not validated yet */
    (void)a4;
    return ipc_semctl(semid, semnum, cmd, (void *)(uintptr_t)arg);
}

/* SYS_time - الوقت الحالي */
static int sys_time(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    (void)a0; (void)a1; (void)a2; (void)a3; (void)a4;
    return timer_get_seconds();
}

#define USER_BRK_MAX (16u * 1024u * 1024u)   /* heap limit per process */

static void brk_release_page(page_directory_t *dir, uintptr_t page)
{
    uintptr_t phys = paging_translate(dir, page) & ~(PAGE_SIZE - 1u);
    if (phys && paging_unmap(dir, page) == 0)
        vmm_free_pages(phys, 1);
}

/* SYS_brk - تغيير heap */
static int sys_brk(uint32_t new_brk, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    process_t *proc;
    page_directory_t *dir;
    uintptr_t cur, page, old_top, new_top;

    (void)a1; (void)a2; (void)a3; (void)a4;
    if (!caller_is_user())
        return -1;

    /* Linux-style: returns the new break, or the unchanged one on failure.
       new_brk == 0 is the way to ask for the current break. */
    proc = &g_processes[g_current_process];
    dir = (page_directory_t *)proc->page_directory;
    cur = proc->user_heap_ptr;
    if (new_brk < proc->user_heap_start || new_brk - proc->user_heap_start > USER_BRK_MAX)
        return (int)cur;

    old_top = (cur + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    new_top = (new_brk + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);

    for (page = old_top; page < new_top; page += PAGE_SIZE) {
        uintptr_t frame = vmm_alloc_pages(1);
        if (frame) {
            memset((void *)(uintptr_t)frame, 0, PAGE_SIZE);
            if (paging_map(dir, page, frame, PAGING_USER | PAGING_RW) == 0)
                continue;
            vmm_free_pages(frame, 1);
        }
        while (page > old_top) {            /* out of memory: undo */
            page -= PAGE_SIZE;
            brk_release_page(dir, page);
        }
        return (int)cur;
    }
    for (page = new_top; page < old_top; page += PAGE_SIZE)
        brk_release_page(dir, page);

    proc->user_heap_ptr = new_brk;
    return (int)new_brk;
}

/* ============================================================
   syscall_handler - معالج المقاطعة 0x80
   ============================================================ */
void syscall_handler(uint32_t *regs)
{
    uint32_t sys_nr = regs[0];  /* eax */

    if (sys_nr >= MAX_SYSCALLS || syscall_table[sys_nr] == NULL) {
        regs[0] = -1;  /* invalid syscall */
        return;
    }

    /* استدعاء syscall */
    syscall_fn_t fn = syscall_table[sys_nr];
    regs[0] = fn(regs[1], regs[2], regs[3], regs[4], regs[5]);
    /* eax = return value */
}

/* ============================================================
   syscall_init - تهيئة جدول syscalls
   ============================================================ */
void syscall_init(void)
{
    int i;

    /* مسح الجدول */
    for (i = 0; i < MAX_SYSCALLS; i++)
        syscall_table[i] = NULL;

    /* تسجيل syscalls */
    syscall_table[SYS_exit]       = sys_exit;
    syscall_table[SYS_fork]       = sys_fork;
    syscall_table[SYS_read]       = sys_read;
    syscall_table[SYS_open]       = sys_open;
    syscall_table[SYS_close]      = sys_close;
    syscall_table[SYS_unlink]     = sys_unlink;
    syscall_table[SYS_rmdir]      = sys_rmdir;
    syscall_table[SYS_mkdir]      = sys_mkdir;
    syscall_table[SYS_rename]     = sys_rename;
    syscall_table[SYS_stat]       = sys_stat;
    syscall_table[SYS_readdir]    = sys_readdir;
    syscall_table[SYS_chdir]      = sys_chdir;
    syscall_table[SYS_dup2]       = sys_dup2;
    syscall_table[SYS_getcwd]     = sys_getcwd;
    syscall_table[SYS_gui_open]   = sys_gui_open;
    syscall_table[SYS_gui_wait]   = sys_gui_wait;
    syscall_table[SYS_gui_close]  = sys_gui_close;
    syscall_table[SYS_gui_add]    = sys_gui_add;
    syscall_table[SYS_gui_set]    = sys_gui_set;
    syscall_table[SYS_gui_get]    = sys_gui_get;
    syscall_table[SYS_gui_value]  = sys_gui_value;
    syscall_table[SYS_lseek]      = sys_lseek;
    syscall_table[SYS_write]      = sys_write;
    syscall_table[SYS_getpid]     = sys_getpid;
    syscall_table[SYS_getppid]    = sys_getppid;
    syscall_table[SYS_wait]       = sys_wait;
    syscall_table[SYS_waitpid]    = sys_waitpid;
    syscall_table[SYS_execve]     = sys_execve;
    syscall_table[SYS_pipe]       = sys_pipe;
    syscall_table[SYS_shmget]     = sys_shmget;
    syscall_table[SYS_shmat]      = sys_shmat;
    syscall_table[SYS_shmdt]      = sys_shmdt;
    syscall_table[SYS_shmctl]     = sys_shmctl;
    syscall_table[SYS_msgget]     = sys_msgget;
    syscall_table[SYS_msgsnd]     = sys_msgsnd;
    syscall_table[SYS_msgrcv]     = sys_msgrcv;
    syscall_table[SYS_msgctl]     = sys_msgctl;
    syscall_table[SYS_semget]     = sys_semget;
    syscall_table[SYS_semop]      = sys_semop;
    syscall_table[SYS_semctl]     = sys_semctl;
    syscall_table[SYS_brk]        = sys_brk;
    syscall_table[SYS_time]       = sys_time;
}

/* ============================================================
   syscall_register - تسجيل syscall مخصص
   ============================================================ */
void syscall_register(int num, syscall_fn_t fn)
{
    if (num >= 0 && num < MAX_SYSCALLS)
        syscall_table[num] = fn;
}
