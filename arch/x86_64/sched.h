#ifndef NEBULA_SCHED64_H
#define NEBULA_SCHED64_H

#include "types.h"

/*
 * Kernel threads, preempted by the 100 Hz timer, round robin, one CPU.
 * Every thread made by thread_create() must be passed to thread_join(),
 * which frees its stack.
 */
#define MAX_THREADS 64

struct frame;

void sched_init(void);                          /* the caller becomes thread 0 */
int  thread_create(void (*fn)(void *), void *arg);  /* id, or -1 */
void thread_exit(void) __attribute__((noreturn));
int  thread_join(int id);                        /* its exit status */
void thread_exit_status(int status) __attribute__((noreturn));

/* a ring 3 thread owning the address space; used by process_create() */
int  thread_create_user(uint64_t *space, uint64_t entry, uint64_t rsp, uint64_t arg);
uint64_t *thread_space(void);

/* processes: the heap ("break"), fork and wait */
struct user_heap { uint64_t start, end; };
struct user_heap *thread_heap(void);
void thread_set_heap(int id, uint64_t start);
int  thread_fork(const struct frame *f);        /* child id, or -1 */
/* a child's id, -1 if no such child, 0 with WNOHANG and none has exited */
int  thread_wait(int pid, int *status, int options);
int  thread_parent(void);                       /* 0 if none */
void thread_reap(void);                         /* free exited orphans */
int  thread_current(void);
void thread_yield(void);
void thread_sleep(uint64_t ticks);

/* called by trap_handler(): returns the frame of the thread to resume */
struct frame *schedule(struct frame *f);

#endif
