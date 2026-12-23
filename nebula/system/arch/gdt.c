/* NebulaOS x86 Global Descriptor Table + TSS setup. */

#include "../include/types.h"
#include "../include/gdt.h"

typedef struct {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t base_middle;
    uint8_t access;
    uint8_t granularity;
    uint8_t base_high;
} __attribute__((packed)) gdt_entry_t;

typedef struct {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) gdt_ptr_t;

extern void gdt_flush(gdt_ptr_t *ptr);
extern void tss_flush(uint16_t selector);
extern void double_fault_task_entry(void);

#define GDT_ENTRIES 7

/* Stack used by the CPU when an interrupt arrives from ring 3, until the
   scheduler installs the real per-process kernel stack. */
#define TSS_BOOT_STACK_SIZE 8192
/* Dedicated stack for the double-fault task. */
#define DF_STACK_SIZE 4096

static gdt_entry_t g_gdt[GDT_ENTRIES];
static gdt_ptr_t g_gdt_ptr;
static tss_t g_tss;
static tss_t g_df_tss;
static uint8_t g_tss_boot_stack[TSS_BOOT_STACK_SIZE] __attribute__((aligned(16)));
static uint8_t g_df_stack[DF_STACK_SIZE] __attribute__((aligned(16)));

static void gdt_set_entry(int index, uint32_t base, uint32_t limit,
                          uint8_t access, uint8_t granularity)
{
    g_gdt[index].base_low = (uint16_t)(base & 0xFFFF);
    g_gdt[index].base_middle = (uint8_t)((base >> 16) & 0xFF);
    g_gdt[index].base_high = (uint8_t)((base >> 24) & 0xFF);
    g_gdt[index].limit_low = (uint16_t)(limit & 0xFFFF);
    g_gdt[index].granularity = (uint8_t)(((limit >> 16) & 0x0F) | (granularity & 0xF0));
    g_gdt[index].access = access;
}

static void tss_zero(tss_t *t)
{
    uint8_t *p = (uint8_t *)t;
    uint32_t i;
    for (i = 0; i < sizeof(*t); i++)
        p[i] = 0;
}

void tss_set_kernel_stack(uint32_t esp0)
{
    g_tss.esp0 = esp0;
}

uint32_t tss_get_kernel_stack(void)
{
    return g_tss.esp0;
}

void tss_set_df_cr3(uint32_t cr3)
{
    g_df_tss.cr3 = cr3;
}

const tss_t *tss_get_main(void)
{
    return &g_tss;
}

void gdt_init(void)
{
    uint32_t cr3;

    g_gdt_ptr.limit = (uint16_t)(sizeof(g_gdt) - 1);
    g_gdt_ptr.base = (uint32_t)g_gdt;

    /* main TSS: only ss0/esp0 matter (software task switching) */
    tss_zero(&g_tss);
    g_tss.ss0 = GDT_KERNEL_DATA;
    g_tss.esp0 = (uint32_t)(g_tss_boot_stack + TSS_BOOT_STACK_SIZE);
    g_tss.iomap_base = (uint16_t)sizeof(tss_t);   /* no I/O bitmap: ring 3 gets no ports */

    /* double-fault TSS: hardware task switch gives us a known-good stack */
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    tss_zero(&g_df_tss);
    g_df_tss.cr3 = cr3;
    g_df_tss.eip = (uint32_t)double_fault_task_entry;
    g_df_tss.eflags = 0x2;                         /* IF = 0 */
    g_df_tss.esp = (uint32_t)(g_df_stack + DF_STACK_SIZE);
    g_df_tss.ss0 = GDT_KERNEL_DATA;
    g_df_tss.esp0 = g_df_tss.esp;
    g_df_tss.cs = GDT_KERNEL_CODE;
    g_df_tss.ss = g_df_tss.ds = g_df_tss.es = GDT_KERNEL_DATA;
    g_df_tss.fs = g_df_tss.gs = GDT_KERNEL_DATA;
    g_df_tss.iomap_base = (uint16_t)sizeof(tss_t);

    gdt_set_entry(0, 0, 0, 0, 0);
    gdt_set_entry(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);   /* 0x08 kernel code */
    gdt_set_entry(2, 0, 0xFFFFFFFF, 0x92, 0xCF);   /* 0x10 kernel data */
    gdt_set_entry(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);   /* 0x18 user code   */
    gdt_set_entry(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);   /* 0x20 user data   */
    gdt_set_entry(5, (uint32_t)&g_tss, sizeof(tss_t) - 1, 0x89, 0x00);     /* 0x28 */
    gdt_set_entry(6, (uint32_t)&g_df_tss, sizeof(tss_t) - 1, 0x89, 0x00);  /* 0x30 */

    gdt_flush(&g_gdt_ptr);
    tss_flush(GDT_TSS);
}
