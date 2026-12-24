/*
 *  NebulaOS IRQ / exception / syscall entry (C side)
 *
 *  Called from the common stubs in arch/gdt_idt.asm with a pointer to the
 *  trap frame on the stack.
 */

#include "../include/trace.h"
#include "../include/types.h"
#include "../include/io.h"
#include "../include/serial.h"
#include "../include/trapframe.h"
#include "../include/panic.h"

extern void pic_send_eoi(uint8_t irq);
extern void syscall_handler(uint32_t *regs);   /* sys/syscall.c */
/* core/process.c (weak: the early test kernels do not link it) */
extern void process_set_syscall_frame(registers_t *frame) __attribute__((weak));

/* ============================================================
   IRQ handlers
   ============================================================ */
typedef void (*irq_handler_t)(registers_t *);
static irq_handler_t irq_routines[16] = {0};
static volatile uint32_t g_spurious_irq7;
static volatile uint32_t g_spurious_irq15;

void irq_register_handler(uint8_t irq, irq_handler_t handler)
{
    if (irq < 16)
        irq_routines[irq] = handler;
}

uint32_t irq_spurious_count(void)
{
    return g_spurious_irq7 + g_spurious_irq15;
}

/* Read the In-Service Register of a PIC (OCW3 0x0B). */
static uint8_t pic_read_isr(uint16_t cmd_port)
{
    outb(0x0B, cmd_port);
    return inb(cmd_port);
}

void irq_handler(registers_t *regs)
{
    uint32_t irq;
    int eoi_sent = 0;

    if (regs->int_no < 32u || regs->int_no >= 48u)
        return;
    irq = regs->int_no - 32u;

    /* Spurious IRQ7 / IRQ15: the PIC raised the line but nothing is in
       service. They must NOT be acknowledged. For IRQ15 the master still
       saw the cascade line (IRQ2) and needs its EOI. */
    if (irq == 7 && !(pic_read_isr(0x20) & 0x80)) {
        g_spurious_irq7++;
        return;
    }
    if (irq == 15 && !(pic_read_isr(0xA0) & 0x80)) {
        g_spurious_irq15++;
        pic_send_eoi(2);
        return;
    }

    /* The scheduler can suspend this IRQ frame while switching stacks.
       Acknowledge the timer first so the next tick can still arrive. */
    if (irq == 0) {
        pic_send_eoi((uint8_t)irq);
        eoi_sent = 1;
    }

    if (irq == 0 && (regs->cs & 3u) == 3u) {
        static uint32_t seen;
        if (seen < 12) {
            ++seen;
            TRACE_H("[trace] timer hit USER code: eip=", regs->eip);
            TRACE_H("[trace]   user esp=", regs->useresp);
            TRACE_H("[trace]   eflags  =", regs->eflags);
        }
    }
    if (irq_routines[irq] != 0)
        irq_routines[irq](regs);

    if (!eoi_sent)
        pic_send_eoi((uint8_t)irq);
}

/* Vectors 48..255 (APIC spurious, stray hardware...): log and ignore. */
void unhandled_interrupt_handler(registers_t *regs)
{
    static uint32_t count;

    if (count++ < 8) {
        serial_write("[irq] unhandled vector ");
        serial_write_dec(regs->int_no);
        serial_write("\n");
    }
}

/* ============================================================
   System calls (int 0x80)
   ============================================================ */
void syscall_dispatch(registers_t *regs)
{
    /* syscall_handler wants an array: [0]=number/result, [1..5]=args */
    uint32_t args[6];

    args[0] = regs->eax;
    args[1] = regs->ebx;
    args[2] = regs->ecx;
    args[3] = regs->edx;
    args[4] = regs->esi;
    args[5] = regs->edi;

    /* Interrupts stay disabled (interrupt gate): the kernel has no locking
       yet, so a syscall must not be preempted by the scheduler. */
    if (process_set_syscall_frame)
        process_set_syscall_frame(regs);     /* fork() clones this frame */
    syscall_handler(args);
    if (process_set_syscall_frame)
        process_set_syscall_frame(0);

    regs->eax = args[0];
}

/* ============================================================
   CPU exceptions
   ============================================================ */

/* Optional hook for faults raised by user mode: return non-zero if the
   fault was handled (e.g. the process was killed and another one runs). */
typedef int (*user_fault_hook_t)(registers_t *);
static user_fault_hook_t g_user_fault_hook;

void exception_set_user_fault_hook(user_fault_hook_t hook)
{
    g_user_fault_hook = hook;
}

void exception_handler(registers_t *regs)
{
    if ((regs->cs & 3u) == 3u) {
        uint32_t cr2 = 0;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        TRACE_D("[trace] EXCEPTION from ring 3: vector ", regs->int_no);
        TRACE_H("[trace]   eip=", regs->eip);
        TRACE_H("[trace]   err=", regs->err_code);
        TRACE_H("[trace]   cr2=", cr2);
    }
    /* #DB and #BP are not errors: log and resume. */
    if (regs->int_no == 1u || regs->int_no == 3u) {
        serial_write(regs->int_no == 3u ? "[bp] eip=" : "[db] eip=");
        serial_write_hex(regs->eip);
        serial_write("\n");
        return;
    }

    if (TRAPFRAME_FROM_USER(regs) && g_user_fault_hook && g_user_fault_hook(regs))
        return;

    panic_exception(regs);
}
