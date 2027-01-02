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

void serial_init(void);
void print(const char *s);
void print_hex(uint64_t v);
void print_field(const char *name, uint64_t v);     /* "  name 0x..." */

void interrupts_init(void);     /* GDT with TSS, IDT, PIC, 100 Hz timer */
uint64_t timer_ticks(void);

int memory_test(void);          /* 1 if all checks pass */

#endif
