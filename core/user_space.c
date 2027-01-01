/*
 *  NebulaOS User Space Implementation
 *
 *  تنفيذ فضاء المستخدم مع فصل kernel/user mode (ring 3 حقيقي)
 *
 *  Each user process owns a page directory (see include/paging.h) that
 *  contains the shared kernel mappings plus its private user window.
 *  The process starts in ring 0 on its own kernel stack, process_bootstrap()
 *  calls user_switch_to_user_mode() and the iret below drops it to ring 3.
 *  From then on every interrupt/syscall enters the kernel on that same
 *  kernel stack (TSS.esp0, updated by process_schedule()).
 */

#include "trace.h"
#include "user_space.h"
#include "process.h"
#include "vmm.h"
#include "paging.h"
#include "gdt.h"
#include "trapframe.h"
#include "user_proc.h"
#include "process_ext.h"
#include "system.h"
#include "string.h"
#include "vgacon.h"
#include "serial.h"
#include "sys/syscall.h"

/* ============================================================
   User Space Constants
   ============================================================ */
#define USER_STACK_SIZE     (64 * 1024)         /* 64KB user stack */
#define USER_HEAP_SIZE      (256 * 1024)        /* 256KB user heap */
#define USER_CODE_START     USER_IMAGE_BASE     /* 0x40000000 */
#define USER_HEAP_START     0x50000000u
#define USER_STACK_TOP      USER_SPACE_END      /* 0x80000000, exclusive */
#define USER_EFLAGS         0x202u              /* IF=1, IOPL=0 */

extern void exception_set_user_fault_hook(int (*hook)(registers_t *));

static process_t *current_user_process(void)
{
    process_t *proc;

    if (g_current_process < 0 || g_current_process >= MAX_PROCESSES)
        return NULL;
    proc = &g_processes[g_current_process];
    return proc->is_user_process ? proc : NULL;
}

/* ============================================================
   A user fault (page fault, #GP, #UD...) kills the process, not the kernel
   ============================================================ */
static int user_fault_handler(registers_t *r)
{
    process_t *proc = current_user_process();
    uint32_t cr2 = 0;

    if (!proc)
        return 0;           /* not a user process: let the kernel panic */

    if (r->int_no == 14u)
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));

    serial_write("[user] pid ");
    serial_write_dec((uint32_t)proc->pid);
    serial_write(" killed: exception ");
    serial_write_dec(r->int_no);
    serial_write(" eip=");
    serial_write_hex(r->eip);
    if (r->int_no == 14u) {
        serial_write(" addr=");
        serial_write_hex(cr2);
    }
    serial_write("\n");

    process_exit(128 + (int)r->int_no);     /* never returns */
    return 1;
}

/* ============================================================
   user_space_init - تهيئة فضاء المستخدم
   ============================================================ */
int user_space_init(void)
{
    static int g_user_space_initialized = 0;

    if (g_user_space_initialized) {
        return 0;
    }

    exception_set_user_fault_hook(user_fault_handler);

    vgacon_print("Initializing User Space...\n");
    g_user_space_initialized = 1;
    return 0;
}

/* ============================================================
   helpers
   ============================================================ */

/* map `pages` zeroed frames at `virt` in `dir` (no CR3 switch needed:
   frames are reached through the kernel identity map) */
static int map_zeroed_pages(page_directory_t *dir, uintptr_t virt, uint32_t pages, uint32_t flags)
{
    uint32_t i;

    for (i = 0; i < pages; i++) {
        uintptr_t frame = vmm_alloc_pages(1);
        if (!frame)
            return -1;
        memset((void *)(uintptr_t)frame, 0, PAGE_SIZE);
        if (paging_map(dir, virt + i * PAGE_SIZE, frame, flags) < 0) {
            vmm_free_pages(frame, 1);
            return -1;
        }
    }
    return 0;
}

static void copy_to_dir(page_directory_t *dir, uintptr_t virt, const uint8_t *src, uint32_t size)
{
    while (size) {
        uintptr_t phys = paging_translate(dir, virt);
        uint32_t chunk = PAGE_SIZE - (virt & (PAGE_SIZE - 1u));
        if (chunk > size)
            chunk = size;
        memcpy((void *)(uintptr_t)phys, src, chunk);
        virt += chunk;
        src += chunk;
        size -= chunk;
    }
}

/* ============================================================
   user_process_create_image - إنشاء عملية مستخدم من image
   ============================================================ */
int user_process_create_image(const void *image, uint32_t size, uint32_t entry_offset)
{
    process_t *proc = NULL;
    page_directory_t *dir;
    uint32_t eflags, code_pages;
    int pid, slot;

    if (!image || size == 0 || size > USER_IMAGE_MAX || entry_offset >= size)
        return -1;
    if (!paging_enabled()) {
        serial_write("[user] paging is not enabled, cannot create user process\n");
        return -1;
    }

    /* The new process becomes READY inside process_create(); keep the
       scheduler away until it is fully set up as a user process. */
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(eflags) :: "memory");

    pid = process_create(NULL, DEFAULT_STACK_SIZE);
    if (pid < 0)
        goto fail_restore;

    for (slot = 0; slot < MAX_PROCESSES; slot++) {
        if (g_processes[slot].pid == pid && g_processes[slot].state != PROCESS_UNUSED) {
            proc = &g_processes[slot];
            break;
        }
    }
    if (!proc)
        goto fail_restore;

    dir = vmm_create_page_directory();
    if (!dir) {
        process_set_autoreap(pid, 1);
        process_terminate(pid);
        process_reap_zombies();
        goto fail_restore;
    }

    code_pages = (size + PAGE_SIZE - 1u) / PAGE_SIZE;
    if (map_zeroed_pages(dir, USER_CODE_START, code_pages, PAGING_USER) < 0 ||
        map_zeroed_pages(dir, USER_STACK_TOP - USER_STACK_SIZE,
                         USER_STACK_SIZE / PAGE_SIZE, PAGING_USER | PAGING_RW) < 0) {
        vmm_destroy_page_directory(dir);
        process_set_autoreap(pid, 1);
        process_terminate(pid);
        process_reap_zombies();
        goto fail_restore;
    }
    copy_to_dir(dir, USER_CODE_START, (const uint8_t *)image, size);

    proc->page_directory = dir;
    proc->code_start = USER_CODE_START;
    proc->code_size = size;
    proc->user_code_start = USER_CODE_START;
    proc->user_stack_start = USER_STACK_TOP;
    proc->user_heap_start = USER_HEAP_START;
    proc->user_heap_ptr = USER_HEAP_START;

    /* user mode context, used by user_switch_to_user_mode() */
    proc->regs.cs = GDT_USER_CODE;
    proc->regs.ds = GDT_USER_DATA;
    proc->regs.es = GDT_USER_DATA;
    proc->regs.fs = GDT_USER_DATA;
    proc->regs.gs = GDT_USER_DATA;
    proc->regs.ss = GDT_USER_DATA;
    proc->regs.esp = USER_STACK_TOP - 16u;
    proc->regs.eip = USER_CODE_START + entry_offset;
    proc->regs.eflags = USER_EFLAGS;

    proc->is_kernel_process = 0;
    proc->is_user_process = 1;          /* last: the scheduler may now run it */

    if (eflags & 0x200u)
        __asm__ volatile("sti" ::: "memory");
    return pid;

fail_restore:
    if (eflags & 0x200u)
        __asm__ volatile("sti" ::: "memory");
    return -1;
}

/* ============================================================
   user_process_create - إنشاء عملية مستخدم (واجهة قديمة)
   Copies 4 KB starting at entry_point to USER_CODE_START.
   ============================================================ */
int user_process_create(const char *filename, void *entry_point)
{
    (void)filename;
    if (!entry_point)
        return -1;
    return user_process_create_image(entry_point, PAGE_SIZE, 0);
}

/* ============================================================
   user_switch_to_user_mode - التبديل للوضع المستخدم
   Called on the process' own kernel stack by process_bootstrap().
   ============================================================ */
extern void user_return_from_frame(registers_t *frame) __attribute__((noreturn));

void user_switch_to_user_mode(process_t *proc)
{
    registers_t frame;

    /* A forked process resumes with the registers of its parent (eax = 0);
       a fresh one starts with everything cleared. */
    if (!process_take_start_frame(proc, &frame)) {
        memset(&frame, 0, sizeof(frame));
        frame.eip = proc->regs.eip;
        frame.useresp = proc->regs.esp;
        frame.eflags = proc->regs.eflags;
    }
    /* never trust segments / flags: ring 3, interrupts on, no I/O privilege */
    frame.cs = GDT_USER_CODE;
    frame.ss = GDT_USER_DATA;
    frame.ds = GDT_USER_DATA;
    frame.eflags = (frame.eflags | 0x200u) & ~0x3000u;

    tss_set_kernel_stack((proc->stack_base + proc->stack_size) & ~0xFu);
    vmm_switch_page_directory((page_directory_t *)proc->page_directory);

    __asm__ volatile("cli" ::: "memory");
#if NEBULA_TRACE
    {
        uintptr_t cr0, cr3, cr4, phys;
        __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
        __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
        __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
        phys = paging_translate((page_directory_t *)proc->page_directory, frame.eip);
        TRACE_H("[trace] CR0=", cr0);
        TRACE_H("[trace] CR3=", cr3);
        TRACE_H("[trace] CR4=", cr4);
        TRACE_D("[trace] paging_enabled()=", paging_enabled());
        TRACE_H("[trace] proc page_directory=", (uint32_t)proc->page_directory);
        TRACE_H("[trace] entry virt->phys   =", phys);
        if (phys) {
            const volatile uint8_t *pp = (const volatile uint8_t *)phys;
            int k;
            TRACE("[trace]   bytes at that physical frame:");
            for (k = 0; k < 16; k++) { serial_write(" "); serial_write_hex(pp[k]); }
            TRACE("\n");
        }
    }
    TRACE_D("[trace] entering ring 3, pid ", proc->pid);
    TRACE_H("[trace]   eip=", frame.eip);
    TRACE_H("[trace]   esp=", frame.useresp);
    {
        const volatile uint8_t *c = (const volatile uint8_t *)(uint32_t)frame.eip;
        int k;
        TRACE("[trace]   code bytes:");
        for (k = 0; k < 16; k++) { serial_write(" "); serial_write_hex(c[k]); }
        TRACE("\n");
    }
#endif
    user_return_from_frame(&frame);
}

/* ============================================================
   user_syscall_handler - معالج استدعاءات النظام من المستخدم
   The int 0x80 gate goes through syscall_dispatch() in arch/irq.c;
   pointer arguments are validated by each syscall (sys/syscall.c).
   ============================================================ */
void user_syscall_handler(struct regs *r)
{
    syscall_handler((uint32_t *)r);
}

/* ============================================================
   user_validate_pointer - التحقق من صحة مؤشر المستخدم
   ============================================================ */
int user_validate_pointer(void *ptr)
{
    return paging_user_range_ok(paging_current_directory(), (uintptr_t)ptr, 1, 0);
}

/* ============================================================
   user_allocate_heap - تخصيص ذاكرة في heap المستخدم
   ============================================================ */
void* user_allocate_heap(size_t size)
{
    process_t *proc = current_user_process();
    uintptr_t start, end, page;

    if (!proc || size == 0)
        return NULL;
    size = (size + 7u) & ~(size_t)7u;
    if (size > USER_HEAP_SIZE ||
        proc->user_heap_ptr + size > proc->user_heap_start + USER_HEAP_SIZE)
        return NULL; /* Out of heap space */

    start = proc->user_heap_ptr;
    end = start + (uint32_t)size;
    for (page = start & ~(PAGE_SIZE - 1u); page < end; page += PAGE_SIZE) {
        if (paging_get_flags((page_directory_t *)proc->page_directory, page) == 0 &&
            map_zeroed_pages((page_directory_t *)proc->page_directory, page, 1,
                             PAGING_USER | PAGING_RW) < 0)
            return NULL;
    }

    proc->user_heap_ptr = end;
    return (void *)(uintptr_t)start;
}

/* ============================================================
   user_copy_from_user / user_copy_to_user
   The whole range is checked against the page tables first.
   ============================================================ */
int user_copy_from_user(void *kernel_dest, const void *user_src, size_t size)
{
    if (!paging_user_range_ok(paging_current_directory(), (uintptr_t)user_src,
                              (uint32_t)size, 0))
        return -1; /* Invalid user pointer */

    memcpy(kernel_dest, user_src, size);
    return 0;
}

int user_copy_to_user(void *user_dest, const void *kernel_src, size_t size)
{
    if (!paging_user_range_ok(paging_current_directory(), (uintptr_t)user_dest,
                              (uint32_t)size, 1))
        return -1; /* Invalid user pointer */

    memcpy(user_dest, kernel_src, size);
    return 0;
}
