/*
 *  Our own GDT and TSS, the IDT, exception reports and the timer.
 */
#include "k64.h"
#include "sched.h"
#include "process.h"

struct idt_entry {
    uint16_t off_low, selector;
    uint8_t  ist, type;
    uint16_t off_mid;
    uint32_t off_high, zero;
} __attribute__((packed));
_Static_assert(sizeof(struct idt_entry) == 16, "64-bit gate");

struct tss {
    uint32_t reserved0;
    uint64_t rsp[3], reserved1, ist[7], reserved2;
    uint16_t reserved3, iomap;
} __attribute__((packed));
_Static_assert(sizeof(struct tss) == 104, "64-bit TSS");

struct table_ptr { uint16_t limit; uint64_t base; } __attribute__((packed));

extern const uint64_t isr_table[49];
extern void syscall_stub(void);

static struct idt_entry idt[256];
static struct tss tss;
/* null, code, data, TSS (two slots), user data, user code */
static uint64_t gdt[7];
static uint8_t fault_stack[8192] __attribute__((aligned(16)));
static volatile uint64_t ticks;

static const char *const names[32] = {
    "divide error", "debug", "NMI", "breakpoint", "overflow", "bound range",
    "invalid opcode", "no FPU", "double fault", "coprocessor overrun",
    "invalid TSS", "segment not present", "stack fault", "general protection",
    "page fault", "reserved", "x87 error", "alignment check", "machine check",
    "SIMD error", "virtualization", "control protection", "reserved",
    "reserved", "reserved", "reserved", "reserved", "reserved",
    "hypervisor injection", "VMM communication", "security", "reserved"
};

uint64_t timer_ticks(void)
{
    return ticks;
}

__attribute__((noreturn))
static void report_and_halt(const struct frame *f)
{
    uint64_t cr2;

    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    print("\r\n[x86_64] *** KERNEL PANIC: ");
    print(names[f->vector]);
    print(" ***\r\n");
    print_field("vector", f->vector);  print_field("error", f->error);  print("\r\n");
    print_field("rip", f->rip);        print_field("rsp", f->rsp);     print("\r\n");
    print_field("cr2", cr2);           print_field("rflags", f->rflags); print("\r\n");
    print_field("rax", f->rax);        print_field("rbx", f->rbx);     print("\r\n");
    print_field("rcx", f->rcx);        print_field("rdx", f->rdx);     print("\r\n");
    print_field("rsi", f->rsi);        print_field("rdi", f->rdi);     print("\r\n");
    for (;;)
        __asm__ volatile("cli; hlt");
}

/* returns the frame to resume, which may belong to another thread */
struct frame *trap_handler(struct frame *f)
{
    if (f->vector == 128) {             /* system call */
        syscall_handler(f);
        return f;
    }
    if (f->vector == 48)                /* thread_yield() */
        return schedule(f);
    if (f->vector >= 32) {              /* hardware interrupt */
        uint8_t irq = (uint8_t)(f->vector - 32);
        if (irq == 7 || irq == 15) {    /* may be spurious: then no EOI */
            uint16_t port = irq == 7 ? 0x20 : 0xA0;
            outb(port, 0x0B);
            if (!(inb(port) & 0x80)) {
                if (irq == 15)
                    outb(0x20, 0x20);
                return f;
            }
        }
        if (irq == 0)
            ticks++;
        if (irq >= 8)
            outb(0xA0, 0x20);
        outb(0x20, 0x20);
        return irq == 0 ? schedule(f) : f;
    }
    if (f->vector == 3) {               /* int3 is survivable */
        print("[x86_64] breakpoint handled\r\n");
        return f;
    }
    if ((f->cs & 3) && f->vector != 8)
        user_fault(f);
    report_and_halt(f);
}

void tss_set_kernel_stack(uint64_t top)
{
    tss.rsp[0] = top;
}

static void gdt_init(void)
{
    uint64_t base = (uintptr_t)&tss;
    struct table_ptr p = { sizeof(gdt) - 1, (uintptr_t)gdt };

    tss.ist[0] = (uintptr_t)(fault_stack + sizeof(fault_stack));
    tss.iomap = sizeof(tss);
    gdt[1] = 0x00AF9A000000FFFFull;
    gdt[2] = 0x00CF92000000FFFFull;
    gdt[3] = (sizeof(tss) - 1) | ((base & 0xFFFFFFull) << 16) |
             (0x89ull << 40) | (((base >> 24) & 0xFFull) << 56);
    gdt[4] = base >> 32;
    gdt[5] = 0x00CFF2000000FFFFull;
    gdt[6] = 0x00AFFA000000FFFFull;
    /* same selectors as boot.S, so the segment registers stay valid */
    __asm__ volatile("lgdt %0" :: "m"(p));
    __asm__ volatile("ltr %w0" :: "r"(0x18));
}

static void idt_init(void)
{
    struct table_ptr p = { sizeof(idt) - 1, (uintptr_t)idt };
    int i;

    for (i = 0; i < 49; i++) {
        uint64_t h = isr_table[i];
        idt[i].off_low = (uint16_t)h;
        idt[i].selector = 0x08;
        idt[i].ist = i == 8 ? 1 : 0;    /* double fault: a stack that works */
        idt[i].type = 0x8E;             /* present interrupt gate */
        idt[i].off_mid = (uint16_t)(h >> 16);
        idt[i].off_high = (uint32_t)(h >> 32);
    }
    {                                   /* int 0x80: ring 3 may use it */
        uint64_t h = (uintptr_t)syscall_stub;
        idt[128] = (struct idt_entry){ (uint16_t)h, 0x08, 0, 0xEE,
            (uint16_t)(h >> 16), (uint32_t)(h >> 32), 0 };
    }
    __asm__ volatile("lidt %0" :: "m"(p));
}

static void pic_and_timer_init(void)
{
    const uint16_t divisor = 1193182 / 100;

    outb(0x20, 0x11);  outb(0xA0, 0x11);    /* start initialisation */
    outb(0x21, 32);    outb(0xA1, 40);      /* vectors 32-47 */
    outb(0x21, 4);     outb(0xA1, 2);       /* cascade on IRQ2 */
    outb(0x21, 1);     outb(0xA1, 1);       /* 8086 mode */
    outb(0x21, 0xFE);  outb(0xA1, 0xFF);    /* only the timer for now */

    outb(0x43, 0x36);
    outb(0x40, (uint8_t)divisor);
    outb(0x40, (uint8_t)(divisor >> 8));
}

void interrupts_init(void)
{
    gdt_init();
    idt_init();
    pic_and_timer_init();
    __asm__ volatile("sti");
}
