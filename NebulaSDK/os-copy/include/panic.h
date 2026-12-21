/*
 *  NebulaOS kernel panic
 */
#ifndef NEBULA_PANIC_H
#define NEBULA_PANIC_H

#include "types.h"
#include "trapframe.h"

/* Print a message + registers + backtrace to serial and screen, then halt. */
void kernel_panic(const char *msg) __attribute__((noreturn));

/* Same, for a CPU exception; regs is the trap frame. */
void panic_exception(registers_t *regs) __attribute__((noreturn));

/* Entered on the double-fault task stack (see arch/gdt_idt.asm). */
void panic_double_fault(void) __attribute__((noreturn));

#define PANIC(msg) kernel_panic(msg)
#define ASSERT(cond) do { if (!(cond)) kernel_panic("ASSERT FAILED: " #cond); } while (0)

#endif
