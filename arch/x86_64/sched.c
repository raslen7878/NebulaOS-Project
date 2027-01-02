/*
 *  Scheduler. A thread that is not running is just a trap frame on its own
 *  stack; switching means returning another frame to isr.S. Each stack sits in
 *  its own slot with an unmapped page below it, so an overflow faults.
 */
#include "k64.h"
#include "mem.h"
#include "sched.h"

#define STACK_PAGES 4
#define STACK_BASE  0x0000300000000000ull
#define SLOT_SIZE   ((STACK_PAGES + 1) * PAGE_SIZE)
#define IDLE        1                   /* thread 0 is the boot thread */

enum state { FREE, READY, SLEEPING, BLOCKED, ZOMBIE };

struct thread {
    struct frame *frame;                /* valid while not running */
    enum state state;
    uint64_t wake;                      /* tick, if SLEEPING */
    int joiner;                         /* BLOCKED until we exit, or -1 */
};

static struct thread threads[MAX_THREADS];
static int current = -1;                /* -1 until sched_init() */

static uint64_t stack_low(int id)       /* the guard page is below this */
{
    return STACK_BASE + (uint64_t)id * SLOT_SIZE + PAGE_SIZE;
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

int thread_create(void (*fn)(void *), void *arg)
{
    uint64_t flags = irq_save(), top;
    struct frame *f;
    uint64_t *word;
    int id;
    size_t i;

    for (id = 0; id < MAX_THREADS && threads[id].state != FREE; id++)
        ;
    if (id == MAX_THREADS || alloc_stack(id)) {
        irq_restore(flags);
        return -1;
    }

    /* the frame isr.S will "return" through the first time */
    top = stack_low(id) + STACK_PAGES * PAGE_SIZE;
    f = (struct frame *)(uintptr_t)top - 1;
    for (word = (uint64_t *)f, i = 0; i < sizeof(*f) / 8; i++)
        word[i] = 0;
    f->rip = (uintptr_t)thread_start;
    f->rdi = (uintptr_t)fn;
    f->rsi = (uintptr_t)arg;
    f->cs = 0x08;
    f->ss = 0x10;
    f->rflags = 0x202;                  /* interrupts on */
    f->rsp = top - 8;                   /* as if thread_start had been called */

    threads[id].frame = f;
    threads[id].joiner = -1;
    threads[id].state = READY;
    irq_restore(flags);
    return id;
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
    irq_save();
    threads[current].state = ZOMBIE;
    if (threads[current].joiner >= 0)
        threads[threads[current].joiner].state = READY;
    thread_yield();
    for (;;)                            /* never scheduled again */
        __asm__ volatile("cli; hlt");
}

void thread_join(int id)
{
    uint64_t flags;

    if (id <= IDLE || id >= MAX_THREADS || id == current)
        return;
    flags = irq_save();
    if (threads[id].state != ZOMBIE && threads[id].state != FREE &&
        threads[id].joiner < 0) {
        threads[id].joiner = current;
        threads[current].state = BLOCKED;
        thread_yield();                 /* returns once it has exited */
    }
    if (threads[id].state == ZOMBIE) {  /* it no longer runs on that stack */
        free_stack(id);
        threads[id].state = FREE;
    }
    irq_restore(flags);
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
