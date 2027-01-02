#ifndef NEBULA_K64_H
#define NEBULA_K64_H

#include "types.h"

static inline void outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port));
}

static inline uint8_t inb(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

struct frame {                          /* in the order isr.S pushes, reversed */
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error;
    uint64_t rip, cs, rflags, rsp, ss;  /* pushed by the CPU */
};
_Static_assert(sizeof(struct frame) == 22 * 8, "frame matches isr.S");

/* turn interrupts off and back to what they were: the lock of a single CPU */
static inline uint64_t irq_save(void)
{
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags)
{
    __asm__ volatile("pushq %0; popfq" :: "r"(flags) : "memory", "cc");
}

#define USER_DS 0x2B            /* ring 3 selectors in interrupts.c */
#define USER_CS 0x33

void serial_init(void);
void print(const char *s);
void print_hex(uint64_t v);
void print_field(const char *name, uint64_t v);     /* "  name 0x..." */

void tss_set_kernel_stack(uint64_t top);
void interrupts_init(void);     /* GDT with TSS, IDT, PIC, 100 Hz timer */
uint64_t timer_ticks(void);

int thread_test(void);          /* 1 if all checks pass */
int memory_test(void);          /* 1 if all checks pass */

#endif
