#ifndef NEBULA_PROCESS64_H
#define NEBULA_PROCESS64_H

#include "k64.h"

/*
 * A process is a thread with its own address space, running in ring 3.
 * process_create() returns an id for thread_join(), which gives the exit
 * status (128 + vector if the CPU killed it), or -1 on failure.
 */
int process_create(const void *elf, size_t size, uint64_t arg);

void syscall_handler(struct frame *f);
void user_fault(const struct frame *f) __attribute__((noreturn));

int process_test(void);         /* 1 if all checks pass */

#endif
