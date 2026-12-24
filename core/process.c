/*
 *  NebulaOS Process Management Implementation
 *
 *  تنفيذ إدارة العمليات - Process Creation, Scheduling, Termination
 */

#include "process.h"
#include "system.h"
#include "string.h"
#include "sched/scheduler.h"
#include "storage.h"
#include "loader/elf.h"
#include "vmm.h"
#include "paging.h"
#include "user_files.h"
#include "gdt.h"
#include "trapframe.h"
#include "process_ext.h"
#include "trace.h"

/* core/user_space.c */
extern void user_switch_to_user_mode(process_t *proc);

/* Release the user address space of a process (user pages, page tables,
   directory). Safe to call on the running process: the CPU is moved to the
   kernel directory first. */
static void process_free_address_space(process_t *proc)
{
    void *dir = proc->page_directory;

    if (!proc->is_user_process || !dir)
        return;
    if (paging_enabled() && vmm_get_current_page_directory() == dir)
        vmm_switch_page_directory(NULL);
    vmm_destroy_page_directory((page_directory_t *)dir);
    proc->page_directory = NULL;
}


/* ============================================================
   Interrupt-safe critical sections (single CPU)
   The timer IRQ calls process_schedule(), so every update of the process
   table must not be interrupted half way.
   ============================================================ */
static inline uint32_t irq_save(void)
{
    uint32_t flags;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static inline void irq_restore(uint32_t flags)
{
    if (flags & 0x200u)
        __asm__ volatile("sti" ::: "memory");
}

/* Per-slot extras (kept out of process_t so its layout is unchanged) */
static registers_t g_start_frame[MAX_PROCESSES];     /* ring 3 context a new process starts with */
static uint8_t g_has_start_frame[MAX_PROCESSES];
static registers_t *g_syscall_frame[MAX_PROCESSES];  /* trap frame of the syscall in progress */
static uint8_t g_autoreap[MAX_PROCESSES];            /* nobody will wait(): free it when it dies */

#define SLOT_OF(p) ((int)((p) - g_processes))

static void process_reap_slot(process_t *child);
static void process_kill_internal(process_t *proc, int code);
static void process_free_address_space(process_t *proc);

static void process_idle_entry(void)
{
    for (;;) __asm__ volatile("sti; hlt");
}

static process_t *process_find_by_pid(int pid)
{
    int i;

    for (i = 0; i < MAX_PROCESSES; i++) {
        if (g_processes[i].state != PROCESS_UNUSED && g_processes[i].pid == pid) {
            return &g_processes[i];
        }
    }

    return NULL;
}

/* ============================================================
   Global Process Table
   ============================================================ */
process_t g_processes[MAX_PROCESSES];
int g_process_count = 0;
int g_current_process = -1;
static int g_next_pid = 1;

/* ============================================================
   process_init - تهيئة نظام العمليات
   ============================================================ */
void process_init(void)
{
    int i;

    if (g_process_count > 0 && g_current_process >= 0) {
        process_t *current = &g_processes[g_current_process];
        if (!current->page_directory) {
            current->page_directory = vmm_get_current_page_directory();
        }
        current->is_kernel_process = true;
        return;
    }

    /* تهيئة جدول العمليات */
    for (i = 0; i < MAX_PROCESSES; i++) {
        memset(&g_processes[i], 0, sizeof(process_t));
        g_processes[i].state = PROCESS_UNUSED;
        g_processes[i].pid = 0;
    }

    g_process_count = 0;
    g_current_process = -1;
    g_next_pid = 1;

    /* إنشاء عملية init (PID 1) */
    process_create(NULL, DEFAULT_STACK_SIZE);
    g_processes[0].pid = 1;
    g_processes[0].ppid = 0;
    g_processes[0].state = PROCESS_RUNNING;
    g_processes[0].page_directory = vmm_get_current_page_directory();
    g_processes[0].is_kernel_process = true;
    g_current_process = 0;
    g_process_count = 1;
}

/* ============================================================
   process_find_free_slot - إيجاد مكان فارغ في جدول العمليات
   ============================================================ */
static int process_find_free_slot(void)
{
    int i;
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (g_processes[i].state == PROCESS_UNUSED)
            return i;
    }
    return -1;
}

/* ============================================================
   process_allocate_pid - تخصيص PID جديد
   ============================================================ */
static int process_allocate_pid(void)
{
    int pid = g_next_pid++;
    if (g_next_pid < 1) g_next_pid = 1; /* تجنب PID 0 */
    return pid;
}

/* ============================================================
   process_setup_stack - إعداد stack للعملية الجديدة
   ============================================================ */
static void process_bootstrap(void)
{
    process_t *proc;
    void (*entry)(void);
    __asm__ volatile("sti" ::: "memory");
    if (g_current_process < 0 || g_current_process >= MAX_PROCESSES)
        for (;;) __asm__ volatile("cli; hlt");
    proc = &g_processes[g_current_process];
    if (proc->is_user_process)
        user_switch_to_user_mode(proc);     /* iret to ring 3, never returns */
    entry = (void (*)(void))proc->eip;
    if (entry)
        entry();
    process_exit(0);
    for (;;) __asm__ volatile("cli; hlt");
}

static uint32_t process_setup_stack(uint32_t stack_base, uint32_t stack_size,
                                   void (*entry)(void))
{
    uint32_t *sp = (uint32_t *)(stack_base + stack_size);
    (void)entry;

    /* Layout expected by context_switch(): ebp, edi..eax, eflags,
       caller ebp, return address. The first run returns into bootstrap. */
    *--sp = (uint32_t)process_bootstrap;
    *--sp = 0;       /* caller ebp */
    *--sp = 0x2;     /* start with interrupts disabled; bootstrap enables them */
    *--sp = 0;       /* eax */
    *--sp = 0;       /* ebx */
    *--sp = 0;       /* ecx */
    *--sp = 0;       /* edx */
    *--sp = 0;       /* esi */
    *--sp = 0;       /* edi */
    *--sp = 0;       /* saved ebp */

    return (uint32_t)sp;
}

/* ============================================================
   process_create - إنشاء عملية جديدة
   ============================================================ */
int process_create(void (*entry)(void), uint32_t stack_size)
{
    int slot, pid;
    process_t *proc;
    void *stack_mem;
    uint32_t flags;

    process_reap_zombies();

    flags = irq_save();

    /* إيجاد مكان فارغ */
    slot = process_find_free_slot();
    if (slot < 0) {
        irq_restore(flags);
        return -1; /* لا توجد أماكن متاحة */
    }

    /* تخصيص ذاكرة للstack */
    stack_mem = kmalloc(stack_size);
    if (!stack_mem) {
        irq_restore(flags);
        return -2; /* فشل في تخصيص الذاكرة */
    }

    /* تخصيص PID */
    pid = process_allocate_pid();

    /* إعداد العملية */
    proc = &g_processes[slot];
    memset(proc, 0, sizeof(process_t));
    g_has_start_frame[slot] = 0;
    g_syscall_frame[slot] = NULL;
    g_autoreap[slot] = 0;
    ufile_clear(slot);

    proc->pid = pid;
    proc->ppid = (g_current_process >= 0) ? g_processes[g_current_process].pid : 0;
    proc->state = PROCESS_READY;
    proc->priority = 1;
    proc->start_time = timer_get_ticks();

    /* إعداد الذاكرة */
    proc->stack_base = (uint32_t)stack_mem;
    proc->stack_size = stack_size;
    proc->esp = process_setup_stack(proc->stack_base, proc->stack_size, entry);
    proc->eip = (uint32_t)(entry ? entry : process_idle_entry);
    proc->ebp = proc->esp;
    proc->page_directory = NULL;
    proc->is_user_process = false;
    proc->is_kernel_process = true;
    proc->user_code_start = 0;
    proc->user_stack_start = 0;
    proc->user_heap_start = 0;
    proc->user_heap_ptr = 0;
    memset(&proc->regs, 0, sizeof(proc->regs));
    proc->regs.eip = proc->eip;
    proc->regs.esp = proc->esp;
    proc->regs.ebp = proc->ebp;
    proc->regs.cs = 0x08;
    proc->regs.ds = 0x10;
    proc->regs.es = 0x10;
    proc->regs.fs = 0x10;
    proc->regs.gs = 0x10;
    proc->regs.ss = 0x10;
    proc->regs.eflags = 0x202;

    /* إعداد الملفات المفتوحة */
    memset(proc->open_files, -1, sizeof(proc->open_files));
    proc->cwd_fd = -1; /* root directory */

    /* ربط بالعملية الأب */
    if (g_current_process >= 0) {
        proc->parent = &g_processes[g_current_process];
        /* إضافة إلى قائمة الأبناء (تبسيط) */
        proc->next_sibling = g_processes[g_current_process].children;
        g_processes[g_current_process].children = proc;
    }

    g_process_count++;

    irq_restore(flags);
    return pid;
}

/* Hooks used by the user mode code (core/user_space.c, arch/irq.c) */
registers_t *process_get_syscall_frame(void)
{
    if (g_current_process < 0 || g_current_process >= MAX_PROCESSES)
        return NULL;
    return g_syscall_frame[g_current_process];
}

void process_set_syscall_frame(registers_t *frame)
{
    if (g_current_process >= 0 && g_current_process < MAX_PROCESSES)
        g_syscall_frame[g_current_process] = frame;
}

int process_take_start_frame(process_t *proc, registers_t *out)
{
    int slot = SLOT_OF(proc);

    if (slot < 0 || slot >= MAX_PROCESSES || !g_has_start_frame[slot])
        return 0;
    *out = g_start_frame[slot];
    g_has_start_frame[slot] = 0;
    return 1;
}

void process_set_autoreap(int pid, int enable)
{
    process_t *proc = process_find_by_pid(pid);
    if (proc)
        g_autoreap[SLOT_OF(proc)] = enable ? 1 : 0;
}

/* ============================================================
   Parent / child bookkeeping
   ============================================================ */
static void process_unlink_child(process_t *child)
{
    process_t *parent = child->parent;
    process_t **pp;

    if (!parent)
        return;
    pp = &parent->children;
    while (*pp) {
        if (*pp == child) {
            *pp = child->next_sibling;
            break;
        }
        pp = &(*pp)->next_sibling;
    }
    child->next_sibling = NULL;
}

/* Children of a dying process go to init (PID 1) and nobody waits for them
   any more, so they are collected automatically when they exit. */
static void process_orphan_children(process_t *dying)
{
    process_t *init = &g_processes[0];
    process_t *child = dying->children;

    dying->children = NULL;
    while (child) {
        process_t *next = child->next_sibling;
        if (dying == init) {
            child->parent = NULL;
            child->next_sibling = NULL;
        } else {
            child->ppid = init->pid;
            child->parent = init;
            child->next_sibling = init->children;
            init->children = child;
        }
        g_autoreap[SLOT_OF(child)] = 1;
        child = next;
    }
}

/* Free everything a zombie still holds and give its slot back. */
static void process_reap_slot(process_t *child)
{
    int slot = SLOT_OF(child);

    process_unlink_child(child);
    process_free_address_space(child);
    if (child->stack_base)
        kfree((void *)child->stack_base);
    if (child->heap_start)
        kfree((void *)child->heap_start);
    memset(child, 0, sizeof(process_t));
    child->state = PROCESS_UNUSED;
    g_has_start_frame[slot] = 0;
    g_syscall_frame[slot] = NULL;
    g_autoreap[slot] = 0;
    ufile_clear(slot);
    g_process_count--;
}

/* Collect zombies nobody is going to wait for. Cheap; called whenever a
   process is created, exits or waits. */
void process_reap_zombies(void)
{
    uint32_t flags = irq_save();
    int i;

    for (i = 0; i < MAX_PROCESSES; i++) {
        process_t *p = &g_processes[i];
        if (p->state == PROCESS_ZOMBIE && g_autoreap[i] && i != g_current_process)
            process_reap_slot(p);
    }
    irq_restore(flags);
}

/* ============================================================
   process_exit - إنهاء عملية
   ============================================================ */
void process_exit(int exit_code)
{
    uint32_t flags;
    process_t *proc;
    int i;

    if (g_current_process < 0)
        return;

    process_reap_zombies();
    proc = &g_processes[g_current_process];

    ufile_clear(g_current_process);     /* descriptors of user programs */

    /* إغلاق جميع الملفات المفتوحة (before we become a zombie) */
    for (i = 0; i < MAX_OPEN_FILES; i++) {
        if (proc->open_files[i] >= 0) {
            storage_close_file(proc->open_files[i]);
            proc->open_files[i] = -1;
        }
    }

    flags = irq_save();     /* stays off: process_schedule() never returns here */
    (void)flags;

    /* تحديث حالة العملية */
    proc->state = PROCESS_ZOMBIE;
    proc->exit_code = exit_code;

    /* user memory can go now: we only need the kernel stack from here on */
    process_free_address_space(proc);
    process_orphan_children(proc);

    /* The current stack cannot be freed until another process is running;
       the parent (process_wait) or process_reap_zombies() reclaims it. */
    /* إشعار العملية الأب */
    if (proc->parent && proc->parent->state == PROCESS_SLEEPING)
        proc->parent->state = PROCESS_READY;

    /* تبديل إلى عملية أخرى */
    process_schedule();
    for (;;) __asm__ volatile("sti; hlt");
}

/* ============================================================
   process_wait_status - انتظار انتهاء عملية ابن
   Returns the PID of the child that was reaped (its exit code goes to
   *status), -1 when there is no (matching) child, or 0 when options has
   WNOHANG (1) and no child has exited yet.
   ============================================================ */
int process_wait_status(int pid, int *status, int options)
{
    int parent_index = g_current_process;
    process_t *parent;

    if (parent_index < 0)
        return -1;
    parent = &g_processes[parent_index];

    for (;;) {
        uint32_t flags = irq_save();
        int has_child = 0, i;

        for (i = 0; i < MAX_PROCESSES; i++) {
            process_t *child = &g_processes[i];
            if (child->state == PROCESS_UNUSED || child == parent ||
                child->ppid != parent->pid || (pid != -1 && child->pid != pid))
                continue;
            has_child = 1;
            if (child->state == PROCESS_ZOMBIE) {
                int code = child->exit_code;
                int cpid = child->pid;
                process_reap_slot(child);
                irq_restore(flags);
                if (status)
                    *status = code;
                return cpid;
            }
        }

        if (!has_child) {
            irq_restore(flags);
            return -1;
        }
        if (options & 1) {          /* WNOHANG */
            irq_restore(flags);
            return 0;
        }

        /* Looked and went to sleep with interrupts off: a child that exits
           from now on finds us SLEEPING and wakes us (no lost wake-up). */
        parent->state = PROCESS_SLEEPING;
        process_schedule();
        while (g_current_process == parent_index && parent->state == PROCESS_SLEEPING) {
            __asm__ volatile("sti; hlt" ::: "memory");
            __asm__ volatile("cli" ::: "memory");
        }
        irq_restore(flags);
    }
}

/* Old interface: returns the exit code of the reaped child (-1 if none). */
int process_wait(int pid)
{
    int status = 0;
    int r = process_wait_status(pid, &status, 0);

    return r < 0 ? -1 : status;
}

/* ============================================================
   process_getpid - الحصول على PID الحالي
   ============================================================ */
int process_getpid(void)
{
    if (g_current_process < 0)
        return 0;
    return g_processes[g_current_process].pid;
}

/* ============================================================
   process_getppid - الحصول على PPID
   ============================================================ */
int process_getppid(void)
{
    if (g_current_process < 0)
        return 0;
    return g_processes[g_current_process].ppid;
}

/* ============================================================
   process_switch_context - تبديل السياق
   ============================================================ */
void process_switch_context(process_t *old_proc, process_t *new_proc)
{
    if (!old_proc || !new_proc)
        return;
    context_switch(&old_proc->esp, &new_proc->esp);
}

/* ============================================================
   process_schedule - جدولة العمليات
   ============================================================ */
void process_schedule(void)
{
    uint32_t flags;
    int current_idx, next_idx, offset;
    process_t *current, *next;

    {
        static uint32_t calls, printed;
        ++calls;
        if ((calls % 100u) == 0 && printed < 6) {
            ++printed;
            TRACE_D("[trace] schedule() calls=", calls);
            TRACE_D("[trace]   process_count=", g_process_count);
            TRACE_D("[trace]   current slot =", g_current_process);
        }
    }
    if (g_process_count <= 0 || g_current_process < 0 ||
        g_current_process >= MAX_PROCESSES)
        return;

    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    current_idx = g_current_process;
    current = &g_processes[current_idx];
    if (current->state == PROCESS_RUNNING)
        current->state = PROCESS_READY;

    next_idx = -1;
    for (offset = 1; offset <= MAX_PROCESSES; ++offset) {
        int candidate = (current_idx + offset) % MAX_PROCESSES;
        if (g_processes[candidate].state == PROCESS_READY) {
            next_idx = candidate;
            break;
        }
    }

    if (next_idx < 0) {
        if (current->state == PROCESS_READY)
            current->state = PROCESS_RUNNING;
        if (flags & 0x200u)
            __asm__ volatile("sti" ::: "memory");
        return;
    }
    if (next_idx == current_idx) {
        current->state = PROCESS_RUNNING;
        if (flags & 0x200u)
            __asm__ volatile("sti" ::: "memory");
        return;
    }

    next = &g_processes[next_idx];
    {
        static uint32_t sw;
        if (sw < 40) {
            ++sw;
            TRACE_D("[trace] switch ", current->pid);
            TRACE_D("[trace]   -> pid ", next->pid);
            TRACE_D("[trace]   user=", next->is_user_process);
            TRACE_H("[trace]   eip=", next->regs.eip);
        }
    }
    next->state = PROCESS_RUNNING;
    g_current_process = next_idx;

    /* ring 3 -> ring 0 transitions of the next process land on ITS kernel
       stack, and it must run in its own address space */
    tss_set_kernel_stack((next->stack_base + next->stack_size) & ~0xFu);
    if (paging_enabled())
        vmm_switch_page_directory(next->is_user_process ?
                                  (page_directory_t *)next->page_directory : NULL);

    process_switch_context(current, next);
    if (flags & 0x200u)
        __asm__ volatile("sti" ::: "memory");
}

/* ============================================================
   process_print_info - طباعة معلومات العمليات
   ============================================================ */
void process_print_info(void)
{
    int i;
    char buf[256];
    
    /* Use sprintf-like function or direct printing */
    for (i = 0; i < MAX_PROCESSES; i++) {
        if (g_processes[i].state != PROCESS_UNUSED) {
            const char *state_str;
            switch (g_processes[i].state) {
                case PROCESS_READY: state_str = "READY"; break;
                case PROCESS_RUNNING: state_str = "RUNNING"; break;
                case PROCESS_SLEEPING: state_str = "SLEEPING"; break;
                case PROCESS_ZOMBIE: state_str = "ZOMBIE"; break;
                case PROCESS_STOPPED: state_str = "STOPPED"; break;
                default: state_str = "UNKNOWN"; break;
            }

            /* Simple output without printf */
            /* In a real implementation, you'd format this properly */
        }
    }
}

/* ============================================================
   System Call Implementations
   ============================================================ */

/* process_fork - إنشاء عملية ابن
   From ring 3 (int 0x80) this is a real fork: the child gets a deep copy of
   the address space and resumes in ring 3 right after the syscall with
   eax = 0. Kernel callers keep the old behaviour. */
static int process_fork_user(process_t *parent)
{
    uint32_t flags = irq_save();
    int pid, pslot = SLOT_OF(parent), cslot;
    process_t *child;
    void *dir;

    pid = process_create(NULL, DEFAULT_STACK_SIZE);
    if (pid < 0) {
        irq_restore(flags);
        return -1;
    }
    child = process_find_by_pid(pid);
    cslot = SLOT_OF(child);

    dir = vmm_clone_page_directory(parent->page_directory);
    if (!dir) {
        /* undo: a zombie nobody waits for is collected by process_reap_zombies() */
        g_autoreap[cslot] = 1;
        process_kill_internal(child, -1);
        irq_restore(flags);
        return -1;
    }

    child->page_directory = dir;
    child->regs = parent->regs;
    child->code_start = parent->code_start;
    child->code_size = parent->code_size;
    child->user_code_start = parent->user_code_start;
    child->user_stack_start = parent->user_stack_start;
    child->user_heap_start = parent->user_heap_start;
    child->user_heap_ptr = parent->user_heap_ptr;
    child->priority = parent->priority;
    memcpy(child->open_files, parent->open_files, sizeof(parent->open_files));
    child->cwd_fd = parent->cwd_fd;
    ufile_clone(pslot, cslot);                  /* the child inherits the descriptors */

    g_start_frame[cslot] = *g_syscall_frame[pslot];
    g_start_frame[cslot].eax = 0;               /* fork() returns 0 in the child */
    g_has_start_frame[cslot] = 1;

    child->is_kernel_process = 0;
    child->is_user_process = 1;                 /* last: the scheduler may now run it */

    irq_restore(flags);
    return pid;
}

int process_fork(void)
{
    int child_pid;
    process_t *parent;
    process_t *child;

    if (g_current_process < 0) {
        return -1;
    }

    parent = &g_processes[g_current_process];
    if (parent->is_user_process && g_syscall_frame[g_current_process])
        return process_fork_user(parent);

    child_pid = process_create((void (*)(void))parent->eip,
                               parent->stack_size ? parent->stack_size : DEFAULT_STACK_SIZE);
    if (child_pid < 0) {
        return -1;
    }

    child = process_find_by_pid(child_pid);
    if (!child) {
        return -1;
    }

    child->code_start = parent->code_start;
    child->code_size = parent->code_size;
    child->heap_size = parent->heap_size;
    child->eip = parent->eip;
    child->ebp = parent->ebp;

    if (parent->stack_base && child->stack_base && parent->stack_size == child->stack_size) {
        memcpy((void *)child->stack_base, (const void *)parent->stack_base, parent->stack_size);
        child->esp = child->stack_base + (parent->esp - parent->stack_base);
        child->ebp = child->stack_base + (parent->ebp - parent->stack_base);
    }

    if (parent->heap_start && parent->heap_size) {
        void *heap_copy = kmalloc(parent->heap_size);
        if (heap_copy) {
            memcpy(heap_copy, (const void *)parent->heap_start, parent->heap_size);
            child->heap_start = (uint32_t)heap_copy;
        } else {
            child->heap_start = 0;
            child->heap_size = 0;
        }
    }

    memcpy(child->open_files, parent->open_files, sizeof(parent->open_files));
    child->cwd_fd = parent->cwd_fd;

    return child_pid;
}

/* sys_exit - إنهاء العملية */
void sys_exit(int status)
{
    process_exit(status);
}

/* sys_wait - انتظار العمليات الأبناء */
int sys_wait(int *status)
{
    int st = 0;
    int pid = process_wait_status(-1, &st, 0);

    if (status && pid > 0)
        *status = st;
    return pid;
}

/* sys_getpid - الحصول على PID */
int sys_getpid(void)
{
    return process_getpid();
}

/* sys_getppid - الحصول على PPID */
int sys_getppid(void)
{
    return process_getppid();
}

/* process_execve - تنفيذ برنامج جديد (تبسيط) */
int process_execve(const char *filename, char *const argv[], char *const envp[])
{
    uint32_t entry_point;
    void *new_stack;
    process_t *proc;

    (void)argv;
    (void)envp;

    if (g_current_process < 0 || !filename) {
        return -1;
    }

    if (elf_load(filename, &entry_point) < 0) {
        return -1;
    }

    proc = &g_processes[g_current_process];
    new_stack = kmalloc(proc->stack_size ? proc->stack_size : DEFAULT_STACK_SIZE);
    if (!new_stack) {
        return -1;
    }

    if (proc->stack_base) {
        kfree((void *)proc->stack_base);
    }

    proc->stack_base = (uint32_t)new_stack;
    proc->stack_size = proc->stack_size ? proc->stack_size : DEFAULT_STACK_SIZE;
    proc->esp = process_setup_stack(proc->stack_base, proc->stack_size, (void (*)(void))entry_point);
    proc->ebp = proc->esp;
    proc->eip = entry_point;
    proc->code_start = entry_point;
    proc->code_size = 0;
    proc->state = PROCESS_RUNNING;
    proc->regs.eip = proc->eip;
    proc->regs.esp = proc->esp;
    proc->regs.ebp = proc->ebp;

    return 0;
}

/* Kill another process (or exit if it is the running one). */
static void process_kill_internal(process_t *proc, int code)
{
    uint32_t flags;

    if (g_current_process >= 0 && proc == &g_processes[g_current_process]) {
        process_exit(code);
        return;
    }
    if (proc->state == PROCESS_UNUSED || proc->state == PROCESS_ZOMBIE)
        return;

    flags = irq_save();
    proc->state = PROCESS_ZOMBIE;
    proc->exit_code = code;
    process_free_address_space(proc);
    process_orphan_children(proc);
    if (proc->stack_base) {
        kfree((void *)proc->stack_base);
        proc->stack_base = 0;
    }
    if (proc->heap_start) {
        kfree((void *)proc->heap_start);
        proc->heap_start = 0;
    }
    if (proc->parent && proc->parent->state == PROCESS_SLEEPING)
        proc->parent->state = PROCESS_READY;
    irq_restore(flags);
}

void process_terminate(int pid)
{
    process_t *proc = process_find_by_pid(pid);

    if (proc)
        process_kill_internal(proc, -1);
}

int process_waitpid(int pid, int *status, int options)
{
    int st = 0;
    int r = process_wait_status(pid, &st, options);

    if (r > 0) {
        if (status)
            *status = st;
        return st;
    }
    return r;
}

int process_kill(int pid, int sig)
{
    process_t *proc = process_find_by_pid(pid);

    (void)sig;

    if (!proc || proc->state == PROCESS_ZOMBIE)
        return -1;

    process_kill_internal(proc, -1);
    return 0;
}
