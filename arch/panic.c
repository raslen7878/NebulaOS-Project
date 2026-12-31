/*
 *  NebulaOS kernel panic
 *
 *  Output goes to the serial port (always) and to the screen:
 *  framebuffer when the GUI is active, VGA text mode otherwise.
 *  Nothing here may allocate, take locks or depend on interrupts.
 */

#include "../include/crashlog.h"
#include "../include/types.h"
#include "../include/serial.h"
#include "../include/vgacon.h"
#include "../include/framebuffer.h"
#include "../include/panic.h"
#include "../include/gdt.h"

/* provided by drivers/framebuffer.c */
extern uint32_t framebuffer_get_width(void);
extern uint32_t framebuffer_get_height(void);
extern void framebuffer_target_end(void);

#define PANIC_MAX_LINES 40
#define BACKTRACE_DEPTH 10

static const char *const g_exc_names[32] = {
    "DIVIDE ERROR", "DEBUG", "NMI", "BREAKPOINT", "OVERFLOW",
    "BOUND RANGE EXCEEDED", "INVALID OPCODE", "DEVICE NOT AVAILABLE",
    "DOUBLE FAULT", "COPROCESSOR SEGMENT OVERRUN", "INVALID TSS",
    "SEGMENT NOT PRESENT", "STACK FAULT", "GENERAL PROTECTION FAULT",
    "PAGE FAULT", "RESERVED", "X87 FPU ERROR", "ALIGNMENT CHECK",
    "MACHINE CHECK", "SIMD FP EXCEPTION", "VIRTUALIZATION", "CONTROL PROTECTION",
    "RESERVED", "RESERVED", "RESERVED", "RESERVED", "RESERVED", "RESERVED",
    "HYPERVISOR INJECTION", "VMM COMMUNICATION", "SECURITY EXCEPTION", "RESERVED"
};

/* ---- line buffer: every line goes to serial, FB and VGA ----------------- */
static char g_lines[PANIC_MAX_LINES][80];
static int g_nlines;
static char g_cur[80];
static int g_cur_len;

static void line_flush(void)
{
    int i;

    if (g_cur_len == 0 && g_nlines >= PANIC_MAX_LINES)
        return;
    g_cur[g_cur_len] = 0;
    serial_write(g_cur);
    serial_write("\n");
    if (g_nlines < PANIC_MAX_LINES) {
        for (i = 0; i <= g_cur_len; i++)
            g_lines[g_nlines][i] = g_cur[i];
        g_nlines++;
    }
    g_cur_len = 0;
}

static void put_str(const char *s)
{
    while (*s && g_cur_len < 78)
        g_cur[g_cur_len++] = *s++;
}

static void put_hex(uint32_t v)
{
    static const char digits[] = "0123456789ABCDEF";
    int i;

    put_str("0X");
    for (i = 7; i >= 0; i--)
        if (g_cur_len < 78)
            g_cur[g_cur_len++] = digits[(v >> (i * 4)) & 0xF];
}

static void put_dec(uint32_t v)
{
    char tmp[11];
    int n = 0;

    if (v == 0)
        tmp[n++] = '0';
    while (v) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (n && g_cur_len < 78)
        g_cur[g_cur_len++] = tmp[--n];
}

static void put_upper(const char *s)
{
    while (*s && g_cur_len < 78) {
        char c = *s++;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        g_cur[g_cur_len++] = c;
    }
}

static void kv(const char *k, uint32_t v)
{
    put_str(k);
    put_str(" ");
    put_hex(v);
}

/* ---- screen -------------------------------------------------------------- */
static void screen_render(void)
{
    int i;

    if (framebuffer_is_available()) {
        uint32_t w = framebuffer_get_width();
        uint32_t h = framebuffer_get_height();
        uint32_t bg = framebuffer_rgb(0x00, 0x20, 0x70);
        uint32_t fg = framebuffer_rgb(0xFF, 0xFF, 0xFF);
        uint32_t hi = framebuffer_rgb(0xFF, 0xD0, 0x40);
        uint32_t maxlen = 1u;
        uint32_t scale;
        uint32_t step;

        for (i = 0; i < g_nlines; i++) {
            uint32_t n = 0;
            while (g_lines[i][n])
                n++;
            if (n > maxlen)
                maxlen = n;
        }
        /* biggest scale (1..3) where the widest line and all lines still fit */
        scale = 3u;
        while (scale > 1u &&
               (32u + maxlen * 6u * scale > w ||
                32u + (uint32_t)g_nlines * 10u * scale > h))
            scale--;
        step = 10u * scale;

        framebuffer_target_end();      /* draw on the real screen, not a RAM target */
        framebuffer_fill_rect(0, 0, w, h, bg);
        for (i = 0; i < g_nlines; i++) {
            uint32_t y = 16u + (uint32_t)i * step;
            if (y + 7u * scale > h)
                break;
            framebuffer_draw_text(16u, y, g_lines[i], scale, i < 3 ? hi : fg);
        }
    } else {
        vgacon_clear();
        for (i = 0; i < g_nlines && i < 25; i++) {
            vgacon_set_cursor((uint32_t)i, 0);
            vgacon_print(g_lines[i]);
        }
    }
}

/* ---- helpers --------------------------------------------------------------- */
extern uint8_t boot_guard[];

static int in_stack_guard(uint32_t p)
{
    return p >= (uint32_t)boot_guard && p < (uint32_t)boot_guard + 4096u;
}

static int plausible_stack_ptr(uint32_t p)
{
    if (in_stack_guard(p))         /* unmapped: reading it would fault again */
        return 0;
    /* No paging yet: anything between 1 MB and 1 GB, word aligned. */
    return (p & 3u) == 0 && p >= 0x100000u && p < 0x40000000u;
}

static void backtrace(uint32_t ebp)
{
    int depth;

    put_str("BACKTRACE:");
    line_flush();
    for (depth = 0; depth < BACKTRACE_DEPTH; depth++) {
        uint32_t next, ret;

        if (!plausible_stack_ptr(ebp) || !plausible_stack_ptr(ebp + 4u))
            break;
        next = *(volatile uint32_t *)ebp;
        ret = *(volatile uint32_t *)(ebp + 4u);
        if (ret == 0)
            break;
        put_str("  FRAME ");
        put_dec((uint32_t)depth);
        put_str(": ");
        put_hex(ret);
        line_flush();
        if (next <= ebp)
            break;
        ebp = next;
    }
}

static void stack_dump(uint32_t esp)
{
    int i;

    if (!plausible_stack_ptr(esp))
        return;
    put_str("STACK AT ");
    put_hex(esp);
    line_flush();
    for (i = 0; i < 8; i += 4) {
        int j;
        put_str("  ");
        for (j = 0; j < 4; j++) {
            uint32_t a = esp + (uint32_t)(i + j) * 4u;
            if (!plausible_stack_ptr(a))
                break;
            put_hex(*(volatile uint32_t *)a);
            put_str(" ");
        }
        line_flush();
    }
}

static void describe_pf(uint32_t err)
{
    put_str("  ");
    put_str((err & 1u) ? "PROTECTION VIOLATION" : "PAGE NOT PRESENT");
    put_str((err & 2u) ? " ON WRITE" : " ON READ");
    put_str((err & 4u) ? " FROM USER" : " FROM KERNEL");
    if (err & 8u)
        put_str(" RESERVED BIT");
    if (err & 16u)
        put_str(" INSTRUCTION FETCH");
    line_flush();
}

static void describe_selector_error(uint32_t err)
{
    put_str("  SELECTOR ");
    put_hex(err & 0xFFF8u);
    put_str((err & 1u) ? " EXTERNAL" : "");
    switch ((err >> 1) & 3u) {
    case 0: put_str(" GDT"); break;
    case 1: put_str(" IDT"); break;
    case 2: put_str(" LDT"); break;
    default: put_str(" IDT"); break;
    }
    line_flush();
}

static volatile int g_panicking;

static void halt_forever(void) __attribute__((noreturn));
static void halt_forever(void)
{
    for (;;)
        __asm__ volatile("cli; hlt");
}

static int enter_panic(void)
{
    __asm__ volatile("cli");
    if (g_panicking) {
        serial_write("\n[panic] nested panic, halting\n");
        return 0;
    }
    g_panicking = 1;
    g_nlines = 0;
    g_cur_len = 0;
    return 1;
}

static void print_control_regs(void)
{
    uint32_t cr0, cr2, cr3, cr4;

    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    kv("CR0", cr0); put_str("  "); kv("CR2", cr2); put_str("  ");
    kv("CR3", cr3); put_str("  "); kv("CR4", cr4);
    line_flush();
}

/* ---- public API -------------------------------------------------------------- */

void panic_exception(registers_t *regs)
{
    uint32_t kernel_esp;
    uint32_t cr2;

    if (!enter_panic())
        halt_forever();

    put_str("NEBULAOS KERNEL PANIC");
    line_flush();
    put_str("EXCEPTION ");
    put_dec(regs->int_no);
    put_str(": ");
    if (regs->int_no < 32u)
        put_str(g_exc_names[regs->int_no]);
    else {
        put_str("UNEXPECTED VECTOR");
    }
    line_flush();
    put_str(TRAPFRAME_FROM_USER(regs) ? "IN USER MODE - RING 3" : "IN KERNEL MODE - RING 0");
    line_flush();

    kv("ERR", regs->err_code); put_str("  ");
    kv("EIP", regs->eip); put_str("  ");
    kv("CS", regs->cs); put_str("  ");
    kv("EFLAGS", regs->eflags);
    line_flush();

    if (regs->int_no == 14u) {
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        put_str("FAULT ADDRESS ");
        put_hex(cr2);
        line_flush();
        describe_pf(regs->err_code);
    } else if (regs->int_no == 13u || regs->int_no == 10u ||
               regs->int_no == 11u || regs->int_no == 12u) {
        if (regs->err_code != 0)
            describe_selector_error(regs->err_code);
    }

    kv("EAX", regs->eax); put_str("  "); kv("EBX", regs->ebx); line_flush();
    kv("ECX", regs->ecx); put_str("  "); kv("EDX", regs->edx); line_flush();
    kv("ESI", regs->esi); put_str("  "); kv("EDI", regs->edi); line_flush();
    kv("EBP", regs->ebp); put_str("  "); kv("DS", regs->ds); line_flush();

    if (TRAPFRAME_FROM_USER(regs)) {
        kv("USER ESP", regs->useresp); put_str("  "); kv("SS", regs->ss);
        line_flush();
        kernel_esp = 0;
    } else {
        /* no stack switch happened: the frame ends where useresp would be */
        kernel_esp = (uint32_t)&regs->useresp;
        kv("ESP", kernel_esp);
        line_flush();
    }
    print_control_regs();

    if (!TRAPFRAME_FROM_USER(regs)) {
        backtrace(regs->ebp);
        stack_dump(kernel_esp);
    }

    put_str("SYSTEM HALTED");
    line_flush();
    screen_render();
    crashlog_save((const char (*)[80])g_lines, g_nlines);
    halt_forever();
}

void kernel_panic(const char *msg)
{
    uint32_t esp, ebp;
    uint32_t ret = (uint32_t)__builtin_return_address(0);

    __asm__ volatile("mov %%esp, %0" : "=r"(esp));
    __asm__ volatile("mov %%ebp, %0" : "=r"(ebp));

    if (!enter_panic())
        halt_forever();

    put_str("NEBULAOS KERNEL PANIC");
    line_flush();
    put_upper(msg ? msg : "(NO MESSAGE)");
    line_flush();
    kv("CALLER", ret); put_str("  "); kv("ESP", esp);
    line_flush();
    print_control_regs();
    backtrace(ebp);
    stack_dump(esp);
    put_str("SYSTEM HALTED");
    line_flush();
    screen_render();
    crashlog_save((const char (*)[80])g_lines, g_nlines);
    halt_forever();
}

/* Runs in the double-fault task: the state of the context that faulted
   twice is in the main TSS. */
void panic_double_fault(void)
{
    const tss_t *t = tss_get_main();

    if (!enter_panic())
        halt_forever();

    put_str("NEBULAOS KERNEL PANIC");
    line_flush();
    put_str("EXCEPTION 8: DOUBLE FAULT");
    line_flush();
    {
        uint32_t cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        put_str(in_stack_guard(cr2) ? "KERNEL STACK OVERFLOW (GUARD PAGE HIT)"
                : "A FAULT OCCURRED WHILE HANDLING ANOTHER FAULT");
        line_flush();
    }
    kv("EIP", t->eip); put_str("  "); kv("CS", t->cs); put_str("  ");
    kv("EFLAGS", t->eflags);
    line_flush();
    kv("EAX", t->eax); put_str("  "); kv("EBX", t->ebx); line_flush();
    kv("ECX", t->ecx); put_str("  "); kv("EDX", t->edx); line_flush();
    kv("ESI", t->esi); put_str("  "); kv("EDI", t->edi); line_flush();
    kv("ESP", t->esp); put_str("  "); kv("EBP", t->ebp); line_flush();
    kv("SS", t->ss); put_str("  "); kv("DS", t->ds); line_flush();
    print_control_regs();
    if ((t->cs & 3u) == 0) {
        backtrace(t->ebp);
        stack_dump(t->esp);
    }
    put_str("SYSTEM HALTED");
    line_flush();
    screen_render();
    crashlog_save((const char (*)[80])g_lines, g_nlines);
    halt_forever();
}
