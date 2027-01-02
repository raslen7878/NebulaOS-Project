/*
 *  Scheduler. A thread that is not running is just a trap frame on its own
 *  stack; switching means returning another frame to isr.S. Each stack sits in
 *  its own slot with an unmapped page below it, so an overflow faults.
 */
#include "k64.h"
#include "mem.h"
#include "sched.h"
#include "syscall.h"

#define STACK_PAGES 4
#define SLOT_SIZE   ((STACK_PAGES + 1) * PAGE_SIZE)
#define IDLE        1                   /* thread 0 is the boot thread */

/* BLOCKED: in thread_join(). WAITING: in thread_wait() */
enum state { FREE, READY, SLEEPING, BLOCKED, WAITING, ZOMBIE };

struct thread {
    struct frame *frame;                /* valid while not running */
    enum state state;
    uint64_t wake;                      /* tick, if SLEEPING */
    int joiner;                         /* BLOCKED until we exit, or -1 */
    uint64_t *space;                    /* NULL: kernel thread */
    int status;
    struct user_heap heap;
    int parent;                         /* who may thread_wait() for us, or -1 */
    int orphan;                         /* nobody will: free us once exited */
};

static struct thread threads[MAX_THREADS];
static int current = -1;                /* -1 until sched_init() */

static uint64_t stack_low(int id)       /* the guard page is below this */
{
    return STACK_BASE + (uint64_t)id * SLOT_SIZE + PAGE_SIZE;
}

static uint64_t stack_top(int id)
{
    return stack_low(id) + STACK_PAGES * PAGE_SIZE;
}

static void load_space(uint64_t *space)
{
    uint64_t cr3;

    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    if (cr3 != (uintptr_t)space)        /* a reload flushes the TLB */
        __asm__ volatile("mov %0, %%cr3" :: "r"((uintptr_t)space) : "memory");
}

static void free_stack(int id)
{
    uint64_t i, page;

    for (i = 0; i < STACK_PAGES; i++) {
        page = paging_unmap(paging_kernel_root(), stack_low(id) + i * PAGE_SIZE);
        if (page)
            pmm_free(page);
    }
}

static int alloc_stack(int id)
{
    uint64_t i, page;

    for (i = 0; i < STACK_PAGES; i++) {
        page = pmm_alloc();
        if (!page || paging_map(paging_kernel_root(),
                                stack_low(id) + i * PAGE_SIZE, page, PAGE_WRITE)) {
            if (page)
                pmm_free(page);
            free_stack(id);
            return -1;
        }
    }
    return 0;
}

static void thread_start(void (*fn)(void *), void *arg)
{
    fn(arg);
    thread_exit();
}

/* free an exited thread: it no longer runs on that stack or space */
static void release(int id)
{
    free_stack(id);
    if (threads[id].space)
        paging_destroy_space(threads[id].space);
    threads[id].state = FREE;
}

void thread_reap(void)
{
    uint64_t flags = irq_save();
    int id;

    for (id = 0; id < MAX_THREADS; id++)
        if (threads[id].state == ZOMBIE && threads[id].orphan)
            release(id);
    irq_restore(flags);
}

/* a slot, a kernel stack and an all-zero frame at its top; interrupts off */
static int new_thread(void)
{
    struct thread *t;
    uint64_t *word;
    size_t i;
    int id;

    thread_reap();
    for (id = 0; id < MAX_THREADS && threads[id].state != FREE; id++)
        ;
    if (id == MAX_THREADS || alloc_stack(id))
        return -1;
    t = &threads[id];
    t->frame = (struct frame *)(uintptr_t)stack_top(id) - 1;
    for (word = (uint64_t *)t->frame, i = 0; i < sizeof(struct frame) / 8; i++)
        word[i] = 0;
    t->frame->rflags = 0x202;           /* interrupts on */
    t->joiner = -1;
    t->space = NULL;
    t->status = 0;
    t->heap.start = t->heap.end = 0;
    t->parent = -1;
    t->orphan = 0;
    return id;
}

int thread_create(void (*fn)(void *), void *arg)
{
    uint64_t flags = irq_save();
    int id = new_thread();

    if (id >= 0) {                      /* what isr.S will "return" to */
        struct frame *f = threads[id].frame;

        f->rip = (uintptr_t)thread_start;
        f->rdi = (uintptr_t)fn;
        f->rsi = (uintptr_t)arg;
        f->cs = 0x08;
        f->ss = 0x10;
        f->rsp = stack_top(id) - 8;     /* as if thread_start had been called */
        threads[id].state = READY;
    }
    irq_restore(flags);
    return id;
}

int thread_create_user(uint64_t *space, uint64_t entry, uint64_t rsp, uint64_t arg)
{
    uint64_t flags = irq_save();
    int id = new_thread();

    if (id >= 0) {
        struct frame *f = threads[id].frame;

        f->rip = entry;
        f->rdi = arg;
        f->cs = USER_CS;
        f->ss = USER_DS;
        f->rsp = rsp;
        threads[id].space = space;
        threads[id].state = READY;
    }
    irq_restore(flags);
    return id;
}

uint64_t *thread_space(void)
{
    return threads[current].space;
}

int thread_current(void)
{
    return current;
}

struct frame *schedule(struct frame *f)
{
    uint64_t now = timer_ticks();
    int i, id, next = IDLE;

    if (current < 0)
        return f;
    threads[current].frame = f;

    for (i = 1; i <= MAX_THREADS; i++) {
        id = (current + i) % MAX_THREADS;
        if (threads[id].state == SLEEPING && now >= threads[id].wake)
            threads[id].state = READY;
        if (id != IDLE && threads[id].state == READY) {
            next = id;
            break;
        }
    }
    current = next;

    /* its address space, and its kernel stack for the way in from ring 3 */
    load_space(threads[next].space ? threads[next].space : paging_kernel_root());
    tss_set_kernel_stack(stack_top(next));
    return threads[next].frame;
}

void thread_yield(void)
{
    __asm__ volatile("int $48" ::: "memory");
}

void thread_sleep(uint64_t n)
{
    uint64_t flags = irq_save();

    threads[current].wake = timer_ticks() + n;
    threads[current].state = SLEEPING;
    thread_yield();
    irq_restore(flags);
}

void thread_exit(void)
{
    thread_exit_status(0);
}

void thread_exit_status(int status)
{
    irq_save();
    threads[current].status = status;
    threads[current].state = ZOMBIE;
    for (int id = 0; id < MAX_THREADS; id++)
        if (threads[id].state != FREE && threads[id].parent == current) {
            threads[id].parent = -1;
            threads[id].orphan = 1;
        }
    if (threads[current].parent >= 0 &&
        threads[threads[current].parent].state == WAITING)
        threads[threads[current].parent].state = READY;
    if (threads[current].joiner >= 0)
        threads[threads[current].joiner].state = READY;
    thread_yield();
    for (;;)                            /* never scheduled again */
        __asm__ volatile("cli; hlt");
}

int thread_join(int id)
{
    uint64_t flags;
    int status = -1;

    if (id <= IDLE || id >= MAX_THREADS || id == current)
        return -1;
    flags = irq_save();
    if (threads[id].parent >= 0 || threads[id].orphan) {
        irq_restore(flags);
        return -1;
    }
    if (threads[id].state != ZOMBIE && threads[id].state != FREE &&
        threads[id].joiner < 0) {
        threads[id].joiner = current;
        threads[current].state = BLOCKED;
        thread_yield();                 /* returns once it has exited */
    }
    if (threads[id].state == ZOMBIE) {  /* it no longer runs on that stack */
        status = threads[id].status;
        release(id);
    }
    irq_restore(flags);
    return status;
}

struct user_heap *thread_heap(void)
{
    return &threads[current].heap;
}

void thread_set_heap(int id, uint64_t start)
{
    threads[id].heap.start = threads[id].heap.end = start;
}

int thread_parent(void)
{
    return threads[current].parent < 0 ? 0 : threads[current].parent;
}

/* called from a system call, so f is the parent's way back to ring 3 */
int thread_fork(const struct frame *f)
{
    uint64_t flags = irq_save();
    uint64_t *space = paging_clone_space(threads[current].space);
    int id = space ? new_thread() : -1;

    if (id >= 0) {
        *threads[id].frame = *f;
        threads[id].frame->rax = 0;             /* what the child sees */
        threads[id].space = space;
        threads[id].heap = threads[current].heap;
        threads[id].parent = current;
        threads[id].state = READY;
    } else if (space) {
        paging_destroy_space(space);
    }
    irq_restore(flags);
    return id;
}

int thread_wait(int pid, int *status, int options)
{
    uint64_t flags = irq_save();
    int id, child, result = -1;

    for (;;) {
        child = 0;
        for (id = 0; id < MAX_THREADS; id++) {
            if (threads[id].state == FREE || threads[id].parent != current ||
                (pid != -1 && pid != id))
                continue;
            child = 1;
            if (threads[id].state == ZOMBIE) {
                if (status)
                    *status = threads[id].status;
                release(id);
                result = id;
                goto out;
            }
        }
        if (!child)
            goto out;
        if (options & WNOHANG) {
            result = 0;
            goto out;
        }
        threads[current].state = WAITING;       /* a child's exit wakes us */
        thread_yield();
    }
out:
    irq_restore(flags);
    return result;
}

static void idle(void *arg)
{
    (void)arg;
    for (;;)
        __asm__ volatile("hlt");
}

void sched_init(void)
{
    uint64_t flags = irq_save();

    threads[0].state = READY;
    if (thread_create(idle, NULL) != IDLE)
        print("[x86_64] no idle thread\r\n");
    current = 0;
    irq_restore(flags);
}
