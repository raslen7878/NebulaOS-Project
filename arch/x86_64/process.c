/*
 *  ELF64 loader and system calls.
 */
#include "process.h"
#include "mem.h"
#include "sched.h"
#include "syscall.h"

#define STACK_TOP   (USER_BASE + 0x40000000ull)
#define STACK_PAGES 4

struct elf_header {
    uint8_t  ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};

struct elf_segment {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};

/* a zeroed user page at va (or the one already there); returns its frame */
static uint8_t *user_page(uint64_t *space, uint64_t va, int writable)
{
    uint64_t page = paging_lookup(space, va), i;

    if (!page) {
        page = pmm_alloc();
        if (!page)
            return NULL;
        for (i = 0; i < PAGE_SIZE; i++)
            ((uint8_t *)(uintptr_t)page)[i] = 0;
        if (paging_map(space, va, page, PAGE_USER | (writable ? PAGE_WRITE : 0))) {
            pmm_free(page);
            return NULL;
        }
    } else if (writable) {              /* two segments share this page */
        paging_allow_write(space, va);
    }
    return (uint8_t *)(uintptr_t)page;  /* identity mapped */
}

/* the image is checked: a bad one must not reach outside itself or user space.
   *top is set to the first page after it, where the heap starts. */
static int load(uint64_t *space, const uint8_t *image, size_t size,
                uint64_t *entry, uint64_t *top)
{
    const struct elf_header *h = (const struct elf_header *)image;
    uint64_t va, i;
    uint16_t n;

    *top = USER_BASE;
    if (size < sizeof(*h) || h->ident[0] != 0x7F || h->ident[1] != 'E' ||
        h->ident[2] != 'L' || h->ident[3] != 'F' || h->ident[4] != 2 ||
        h->type != 2 || h->machine != 62 ||
        h->phentsize != sizeof(struct elf_segment) || h->phoff > size ||
        (uint64_t)h->phnum * sizeof(struct elf_segment) > size - h->phoff)
        return -1;

    for (n = 0; n < h->phnum; n++) {
        const struct elf_segment *s =
            (const struct elf_segment *)(image + h->phoff) + n;

        if (s->type != 1 || !s->memsz)  /* PT_LOAD only */
            continue;
        if (s->filesz > s->memsz || s->offset > size ||
            s->filesz > size - s->offset || s->vaddr < USER_BASE ||
            s->memsz > (16u << 20) ||
            s->vaddr > STACK_TOP - (64u << 20))
            return -1;
        va = (s->vaddr + s->memsz + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
        if (va > *top)
            *top = va;
        for (va = s->vaddr & ~(PAGE_SIZE - 1); va < s->vaddr + s->memsz; va += PAGE_SIZE)
            if (!user_page(space, va, s->flags & 2))
                return -1;
        for (i = 0; i < s->filesz; i++) {
            va = s->vaddr + i;
            *(uint8_t *)(uintptr_t)paging_lookup(space, va) = image[s->offset + i];
        }
    }
    *entry = h->entry;
    return h->entry >= USER_BASE && h->entry < STACK_TOP ? 0 : -1;
}

int process_create(const void *elf, size_t size, uint64_t arg)
{
    uint64_t *space = paging_new_space(), entry, top, i;
    int id;

    if (!space)
        return -1;
    if (load(space, elf, size, &entry, &top))
        goto fail;
    for (i = 1; i <= STACK_PAGES; i++)  /* nothing below: overflow faults */
        if (!user_page(space, STACK_TOP - i * PAGE_SIZE, 1))
            goto fail;
    {
        uint64_t flags = irq_save();    /* it must not run without its heap */

        id = thread_create_user(space, entry, STACK_TOP, arg);
        if (id >= 0)
            thread_set_heap(id, top);
        irq_restore(flags);
    }
    if (id >= 0)
        return id;
fail:
    paging_destroy_space(space);
    return -1;
}

/* ---- system calls: interrupts are off, CR3 is the caller's ---- */

static int64_t sys_write(uint64_t fd, uint64_t buf, uint64_t len)
{
    uint64_t i;
    char s[2] = { 0, 0 };

    if ((fd != 1 && fd != 2) || len > 4096 ||
        !paging_user_ok(thread_space(), buf, len, 0))
        return -1;
    for (i = 0; i < len; i++) {
        s[0] = ((const char *)(uintptr_t)buf)[i];
        print(s);
    }
    return (int64_t)len;
}

/* grow or shrink the heap to want; anything out of range just asks */
static uint64_t sys_brk(uint64_t want)
{
    struct user_heap *heap = thread_heap();
    uint64_t *space = thread_space();
    uint64_t old_top, new_top, page;

    if (want < heap->start || want - heap->start > BRK_MAX)
        return heap->end;
    old_top = (heap->end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    new_top = (want + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    for (page = old_top; page < new_top; page += PAGE_SIZE)
        if (!user_page(space, page, 1)) {       /* out of memory: undo */
            while (page > old_top) {
                page -= PAGE_SIZE;
                pmm_free(paging_unmap(space, page));
            }
            return heap->end;
        }
    for (page = new_top; page < old_top; page += PAGE_SIZE)
        pmm_free(paging_unmap(space, page));
    heap->end = want;
    return want;
}

static int64_t sys_waitpid(int pid, uint64_t status_ptr, int options)
{
    int status = 0, r;

    if (status_ptr && !paging_user_ok(thread_space(), status_ptr, sizeof(int), 1))
        return -1;
    r = thread_wait(pid, &status, options);
    if (r > 0 && status_ptr)
        *(int *)(uintptr_t)status_ptr = status;
    return r;
}

void syscall_handler(struct frame *f)
{
    switch (f->rax) {
    case SYS_EXIT:
        thread_exit_status((int)(f->rdi & 255));
    case SYS_FORK:
        f->rax = (uint64_t)thread_fork(f);
        break;
    case SYS_BRK:
        f->rax = sys_brk(f->rdi);
        break;
    case SYS_WAITPID:
        f->rax = (uint64_t)sys_waitpid((int)f->rdi, f->rsi, (int)f->rdx);
        break;
    case SYS_GETPPID:
        f->rax = (uint64_t)thread_parent();
        break;
    case SYS_WRITE:
        f->rax = (uint64_t)sys_write(f->rdi, f->rsi, f->rdx);
        break;
    case SYS_GETPID:
        f->rax = (uint64_t)thread_current();
        break;
    case SYS_YIELD:
        thread_yield();
        f->rax = 0;
        break;
    default:
        f->rax = (uint64_t)-1;
    }
}

/* an exception in ring 3 ends the process, not the system */
void user_fault(const struct frame *f)
{
    print("[x86_64] process killed by exception");
    print_field("vector", f->vector);
    print_field("rip", f->rip);
    print("\r\n");
    thread_exit_status(128 + (int)f->vector);
}
