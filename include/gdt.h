/*
 *  NebulaOS GDT / TSS
 *
 *  Selectors:
 *    0x08 kernel code   0x10 kernel data
 *    0x1B user code     0x23 user data      (RPL 3 included)
 *    0x28 main TSS      0x30 double-fault TSS
 */
#ifndef NEBULA_GDT_H
#define NEBULA_GDT_H

#include "types.h"

#define GDT_KERNEL_CODE   0x08
#define GDT_KERNEL_DATA   0x10
#define GDT_USER_CODE     0x1B
#define GDT_USER_DATA     0x23
#define GDT_TSS           0x28
#define GDT_DF_TSS        0x30

typedef struct {
    uint32_t prev_task;
    uint32_t esp0, ss0, esp1, ss1, esp2, ss2;
    uint32_t cr3, eip, eflags;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint32_t es, cs, ss, ds, fs, gs;
    uint32_t ldt;
    uint16_t trap, iomap_base;
} __attribute__((packed)) tss_t;

void gdt_init(void);

/* Stack the CPU switches to when an interrupt arrives from ring 3.
   Must be called on every context switch to a user process (step 4). */
void tss_set_kernel_stack(uint32_t esp0);
uint32_t tss_get_kernel_stack(void);

/* CR3 the double-fault task runs with. Call it after enabling paging
   (step 3) with the kernel page directory. */
void tss_set_df_cr3(uint32_t cr3);

/* TSS image of the context that took the double fault. */
const tss_t *tss_get_main(void);

#endif
