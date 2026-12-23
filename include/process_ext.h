/*
 *  NebulaOS process management - additions (step 5)
 */
#ifndef NEBULA_PROCESS_EXT_H
#define NEBULA_PROCESS_EXT_H

#include "types.h"
#include "process.h"
#include "trapframe.h"

#define WNOHANG 1

/* Wait for a child. Returns the reaped child's PID (exit code in *status),
   -1 when there is no matching child, 0 for WNOHANG with nothing to reap. */
int process_wait_status(int pid, int *status, int options);

/* Free zombies that nobody waits for (orphans, autoreap tasks). */
void process_reap_zombies(void);

/* Mark a process as "nobody will wait for it": its slot and stack are freed
   automatically when it exits. */
void process_set_autoreap(int pid, int enable);

/* arch/irq.c: remember the trap frame of the syscall in progress (fork needs it). */
void process_set_syscall_frame(registers_t *frame);

/* The trap frame of the syscall in progress in the running process (or NULL). */
registers_t *process_get_syscall_frame(void);

/* core/user_space.c: ring 3 context a forked process must start with. */
int process_take_start_frame(process_t *proc, registers_t *out);

#endif
