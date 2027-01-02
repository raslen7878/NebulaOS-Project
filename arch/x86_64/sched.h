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
void thread_join(int id);
void thread_yield(void);
void thread_sleep(uint64_t ticks);

/* called by trap_handler(): returns the frame of the thread to resume */
struct frame *schedule(struct frame *f);

#endif
