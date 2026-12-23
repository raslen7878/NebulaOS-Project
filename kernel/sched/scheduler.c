/* Round-robin scheduler facade shared with the process table. */

#include "../../include/sched/scheduler.h"
#include "../../include/cpu.h"
#include "../../include/process.h"
#include "../../include/pit.h"
#include "../../include/process_ext.h"

static int g_scheduler_initialized;

void scheduler_init(void)
{
    if (g_scheduler_initialized)
        return;
    g_scheduler_initialized = 1;
    cpu_set_scheduler_hook(scheduler_tick);
    pit_register_callback(cpu_scheduler_tick);
}

int task_create(void (*entry)(void), uint32_t stack_size, int priority)
{
    int pid, i;
    if (!g_scheduler_initialized || !entry || !stack_size)
        return -1;
    pid = process_create(entry, stack_size);
    if (pid < 0)
        return pid;
    process_set_autoreap(pid, 1);   /* tasks are never wait()ed for: free them when they exit */
    for (i = 0; i < MAX_PROCESSES; ++i) {
        if (g_processes[i].pid == pid && g_processes[i].state != PROCESS_UNUSED) {
            g_processes[i].priority = priority < 0 ? 0 : priority;
            break;
        }
    }
    return pid;
}

void task_yield(void)
{
    if (g_scheduler_initialized)
        process_schedule();
}

void scheduler_start(void)
{
    task_yield();
}

int task_get_current(void)
{
    int pid = process_getpid();
    return pid > 1 ? pid : 0;
}

int task_get_count(void)
{
    int i, count = 0;
    for (i = 0; i < MAX_PROCESSES; ++i)
        if (g_processes[i].state != PROCESS_UNUSED &&
            g_processes[i].pid > 1 && g_processes[i].state != PROCESS_ZOMBIE)
            ++count;
    return count;
}

void task_sleep(int pid)
{
    int i;
    for (i = 0; i < MAX_PROCESSES; ++i) {
        if (g_processes[i].pid == pid &&
            g_processes[i].state != PROCESS_UNUSED &&
            g_processes[i].state != PROCESS_ZOMBIE) {
            g_processes[i].state = PROCESS_SLEEPING;
            if (i == g_current_process) {
                process_schedule();
                while (g_current_process == i &&
                       g_processes[i].state == PROCESS_SLEEPING) {
                    __asm__ volatile("sti; hlt" ::: "memory");
                    process_schedule();
                }
            }
            return;
        }
    }
}

void task_wake(int pid)
{
    int i;
    for (i = 0; i < MAX_PROCESSES; ++i) {
        if (g_processes[i].pid == pid &&
            g_processes[i].state == PROCESS_SLEEPING) {
            g_processes[i].state = PROCESS_READY;
            return;
        }
    }
}

void task_exit(int pid)
{
    process_terminate(pid);
}

void scheduler_tick(uint32_t ticks)
{
    (void)ticks;
    if (g_current_process >= 0 &&
        g_processes[g_current_process].state == PROCESS_RUNNING)
        ++g_processes[g_current_process].ticks_run;
    process_schedule();
}
