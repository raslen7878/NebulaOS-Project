/* NebulaOS x86 Interrupt Descriptor Table setup. */

#include "../include/types.h"
#include "../include/gdt.h"

typedef struct {
    uint16_t base_low;
    uint16_t selector;
    uint8_t zero;
    uint8_t flags;
    uint16_t base_high;
} __attribute__((packed)) idt_entry_t;

typedef struct {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) idt_ptr_t;

#define IDT_INT_GATE_K   0x8E   /* present, DPL0, 32-bit interrupt gate */
#define IDT_INT_GATE_U   0xEE   /* present, DPL3 (callable with int from ring 3) */
#define IDT_TASK_GATE    0x85   /* present, DPL0, task gate */

#define VEC_DOUBLE_FAULT 8
#define VEC_IRQ_BASE     32
#define VEC_SYSCALL      0x80
#define UNHANDLED_STUB_SIZE 12  /* must match arch/gdt_idt.asm */

extern void idt_load(idt_ptr_t *ptr);
extern void (*exception_stub_table[32])(void);
extern void (*irq_stub_table[16])(void);
extern void isr_syscall(void);
extern uint8_t unhandled_stubs[];      /* vectors 48..255, 12 bytes each */

static idt_entry_t g_idt[256];
static idt_ptr_t g_idt_ptr;

static void idt_set_gate(uint8_t vector, uint32_t handler, uint16_t selector, uint8_t flags)
{
    g_idt[vector].base_low = (uint16_t)(handler & 0xFFFF);
    g_idt[vector].base_high = (uint16_t)((handler >> 16) & 0xFFFF);
    g_idt[vector].selector = selector;
    g_idt[vector].zero = 0;
    g_idt[vector].flags = flags;
}

void idt_init(void)
{
    int index;

    for (index = 0; index < 256; index++)
        idt_set_gate((uint8_t)index, 0, 0, 0);

    /* CPU exceptions 0..31 */
    for (index = 0; index < 32; ++index)
        idt_set_gate((uint8_t)index,
                     (uint32_t)exception_stub_table[index], GDT_KERNEL_CODE, IDT_INT_GATE_K);

    /* #DF runs in its own task so it still works after a kernel stack overflow */
    idt_set_gate(VEC_DOUBLE_FAULT, 0, GDT_DF_TSS, IDT_TASK_GATE);

    /* hardware IRQ 0..15 -> vectors 32..47 (all of them, spurious IRQ7/15 included) */
    for (index = 0; index < 16; ++index)
        idt_set_gate((uint8_t)(VEC_IRQ_BASE + index),
                     (uint32_t)irq_stub_table[index], GDT_KERNEL_CODE, IDT_INT_GATE_K);

    /* everything else: logged and ignored instead of #GP */
    for (index = 48; index < 256; ++index)
        idt_set_gate((uint8_t)index,
                     (uint32_t)(unhandled_stubs + (index - 48) * UNHANDLED_STUB_SIZE),
                     GDT_KERNEL_CODE, IDT_INT_GATE_K);

    /* system calls: int 0x80, the only gate user mode may use */
    idt_set_gate(VEC_SYSCALL, (uint32_t)isr_syscall, GDT_KERNEL_CODE, IDT_INT_GATE_U);

    g_idt_ptr.limit = (uint16_t)(sizeof(g_idt) - 1);
    g_idt_ptr.base = (uint32_t)g_idt;
    idt_load(&g_idt_ptr);
}
