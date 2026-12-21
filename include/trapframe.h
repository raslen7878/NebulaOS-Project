/*
 *  NebulaOS trap frame
 *
 *  Layout of the stack seen by exception_handler / irq_handler /
 *  syscall_dispatch (built by the stubs in arch/gdt_idt.asm).
 *  useresp and ss are only valid when (cs & 3) == 3, i.e. the CPU
 *  switched from ring 3 to ring 0 for this interrupt.
 */
#ifndef NEBULA_TRAPFRAME_H
#define NEBULA_TRAPFRAME_H

#include "types.h"

typedef struct {
    uint32_t ds;                                       /* saved data segment   */
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;   /* pusha                */
    uint32_t int_no, err_code;                         /* pushed by the stub   */
    uint32_t eip, cs, eflags, useresp, ss;             /* pushed by the CPU    */
} __attribute__((packed)) registers_t;

#define TRAPFRAME_FROM_USER(r)  (((r)->cs & 3u) == 3u)

#endif
