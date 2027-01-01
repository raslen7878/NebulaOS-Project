/*
 *  NebulaOS ELF loader for ring 3 and execve (step 6)
 *
 *  Everything is built in a NEW address space first; the running process is
 *  only touched at the very end, so a bad file leaves it untouched.
 *  The loader writes into physical frames through the kernel identity map, so
 *  read-only user pages need no temporary writable mapping.
 *  Runs with interrupts off (it is called from int 0x80, or disables them
 *  itself): fs.c and fatfs.c keep global state and have no locking yet.
 */
#include "user_exec.h"
#include "user_proc.h"
#include "user_files.h"
#include "user_console.h"
#include "process.h"
#include "process_ext.h"
#include "trapframe.h"
#include "paging.h"
#include "uaccess.h"
#include "vmm.h"
#include "gdt.h"
#include "fs.h"
#include "string.h"
#include "serial.h"

#define USER_STACK_SIZE   (64u * 1024u)
#define USER_STACK_TOP    USER_SPACE_END
#define USER_HEAP_START_  0x50000000u
#define USER_EFLAGS       0x202u

#define S_IFMT_MASK  0170000
#define S_IFREG_VAL  0100000

#define PT_LOAD  1u
#define PF_X     1u
#define PF_W     2u
#define MAX_IMAGE_PAGES  4096u            /* 16 MB of loaded segments */

typedef struct {
    uint8_t  e_ident[16];
    uint16_t e_type, e_machine;
    uint32_t e_version, e_entry, e_phoff, e_shoff, e_flags;
    uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
} __attribute__((packed)) uexec_ehdr_t;

typedef struct {
    uint32_t p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align;
} __attribute__((packed)) uexec_phdr_t;

/* ---------------- argument collection ---------------- */
typedef struct {
    uint32_t count, argc;                 /* strings so far / how many are argv */
    uint32_t used;
    uint32_t off[UEXEC_MAX_STRINGS];
    char     buf[UEXEC_MAX_BYTES];
} uexec_args_t;

static uexec_args_t g_args;               /* one at a time: interrupts are off */

static uint32_t irq_off(void)
{
    uint32_t f;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(f) :: "memory");
    return f;
}

static void irq_back(uint32_t f)
{
    if (f & 0x200u)
        __asm__ volatile("sti" ::: "memory");
}

int user_copy_string(char *dst, uint32_t max, uint32_t user_src)
{
    page_directory_t *dir = paging_current_directory();
    uint32_t i;

    for (i = 0; i < max; i++) {
        uintptr_t addr = user_src + i;
        if (addr < user_src)
            return -1;                                   /* wrapped */
        if (i == 0 || (addr & (PAGE_SIZE - 1u)) == 0)
            if (!paging_user_range_ok(dir, addr, 1, 0))
                return -1;
        uaccess_begin();
        dst[i] = *(const char *)(uintptr_t)addr;
        uaccess_end();
        if (dst[i] == '\0')
            return (int)i;
    }
    return -1;                                           /* too long */
}

static int args_add_kernel(uexec_args_t *a, const char *s)
{
    uint32_t len = (uint32_t)strlen(s) + 1u;

    if (a->count >= UEXEC_MAX_STRINGS || len > UEXEC_MAX_BYTES - a->used)
        return -1;
    memcpy(a->buf + a->used, s, len);
    a->off[a->count++] = a->used;
    a->used += len;
    return 0;
}

static int args_add_user(uexec_args_t *a, uint32_t user_str)
{
    int len;

    if (a->count >= UEXEC_MAX_STRINGS)
        return -1;
    len = user_copy_string(a->buf + a->used, UEXEC_MAX_BYTES - a->used, user_str);
    if (len < 0)
        return -1;
    a->off[a->count++] = a->used;
    a->used += (uint32_t)len + 1u;
    return 0;
}

/* argv/envp from kernel pointers */
static int args_from_kernel(uexec_args_t *a, const char *path,
                            char *const argv[], char *const envp[])
{
    uint32_t i;

    memset(a, 0, sizeof(*a));
    if (argv && argv[0]) {
        for (i = 0; argv[i]; i++)
            if (args_add_kernel(a, argv[i]) < 0)
                return -1;
    } else if (args_add_kernel(a, path) < 0) {
        return -1;
    }
    a->argc = a->count;
    if (envp)
        for (i = 0; envp[i]; i++)
            if (args_add_kernel(a, envp[i]) < 0)
                return -1;
    return 0;
}

/* argv/envp from user pointers (arrays of user pointers ending with 0) */
static int user_ptr_at(uint32_t array, uint32_t index, uint32_t *out)
{
    uintptr_t addr = array + index * 4u;

    if (addr < array || !paging_user_range_ok(paging_current_directory(), addr, 4, 0))
        return -1;
    uaccess_begin();
    *out = *(const uint32_t *)(uintptr_t)addr;
    uaccess_end();
    return 0;
}

static int args_from_user(uexec_args_t *a, const char *path,
                          uint32_t uargv, uint32_t uenvp)
{
    uint32_t i, p;

    memset(a, 0, sizeof(*a));
    if (uargv) {
        for (i = 0; ; i++) {
            if (user_ptr_at(uargv, i, &p) < 0)
                return -1;
            if (!p)
                break;
            if (args_add_user(a, p) < 0)
                return -1;
        }
    }
    if (a->count == 0 && args_add_kernel(a, path) < 0)
        return -1;
    a->argc = a->count;
    if (uenvp) {
        for (i = 0; ; i++) {
            if (user_ptr_at(uenvp, i, &p) < 0)
                return -1;
            if (!p)
                break;
            if (args_add_user(a, p) < 0)
                return -1;
        }
    }
    return 0;
}

/* ---------------- building the new address space ---------------- */
static void put_bytes(page_directory_t *dir, uintptr_t virt, const void *src, uint32_t n)
{
    const uint8_t *s = (const uint8_t *)src;

    while (n) {
        uintptr_t phys = paging_translate(dir, virt);
        uint32_t chunk = PAGE_SIZE - (virt & (PAGE_SIZE - 1u));
        if (chunk > n)
            chunk = n;
        memcpy((void *)(uintptr_t)phys, s, chunk);
        virt += chunk;
        s += chunk;
        n -= chunk;
    }
}

static int map_fresh_page(page_directory_t *dir, uintptr_t va, uint32_t flags)
{
    uintptr_t frame = vmm_alloc_pages(1);

    if (!frame)
        return -1;
    memset((void *)(uintptr_t)frame, 0, PAGE_SIZE);
    if (paging_map(dir, va, frame, flags) < 0) {
        vmm_free_pages(frame, 1);
        return -1;
    }
    return 0;
}

/* Initial stack in the new address space. Returns the user ESP, or 0. */
static uintptr_t build_stack(page_directory_t *dir, const uexec_args_t *a)
{
    uint32_t strings = (a->used + 3u) & ~3u;
    uint32_t nptr = a->count + 2u;                      /* + the two NULLs */
    uintptr_t strbase, esp, i, word, argc_slot;
    uint32_t bottom = USER_STACK_TOP - USER_STACK_SIZE;

    for (i = 0; i < USER_STACK_SIZE / PAGE_SIZE; i++)
        if (map_fresh_page(dir, bottom + i * PAGE_SIZE, PAGING_USER | PAGING_RW) < 0)
            return 0;

    strbase = USER_STACK_TOP - 16u - strings;
    esp = (strbase - 4u - 4u * nptr) & ~15u;
    if (esp < bottom + PAGE_SIZE)
        return 0;

    put_bytes(dir, strbase, a->buf, a->used);

    argc_slot = esp;
    word = a->argc;
    put_bytes(dir, argc_slot, &word, 4);
    for (i = 0; i < a->argc; i++) {
        word = strbase + a->off[i];
        put_bytes(dir, esp + 4u + 4u * i, &word, 4);
    }
    word = 0;
    put_bytes(dir, esp + 4u + 4u * a->argc, &word, 4);
    for (i = a->argc; i < a->count; i++) {
        word = strbase + a->off[i];
        put_bytes(dir, esp + 8u + 4u * i, &word, 4);
    }
    word = 0;
    put_bytes(dir, esp + 8u + 4u * a->count, &word, 4);
    return esp;
}

/* "ld -Ttext=0x40000000" puts the ELF headers in a read-only segment just
   below the image (0x3FFFF000). Nothing needs it at run time: skip it. */
static int seg_skippable(const uexec_phdr_t *p)
{
    uintptr_t end = p->p_vaddr + p->p_memsz;

    return end >= p->p_vaddr && end <= USER_IMAGE_BASE &&
           !(p->p_flags & (PF_W | PF_X));
}

typedef struct {
    uint32_t entry;
    uintptr_t base, end;                    /* lowest / highest loaded address */
    uintptr_t esp;
} uexec_image_t;

/* Reads the ELF file into `dir` (segments + stack). 0 or -1. */
static int load_elf(const char *path, const uexec_args_t *args,
                    page_directory_t *dir, uexec_image_t *img)
{
    fs_stat_t st;
    uexec_ehdr_t eh;
    uexec_phdr_t ph[UEXEC_MAX_PHDRS];
    uint32_t size, i, pages = 0, entry_ok = 0;
    int fd, rc = -1;

    if (fs_stat(path, &st) < 0 || ((uint32_t)st.st_mode & S_IFMT_MASK) != S_IFREG_VAL)
        return -1;
    size = (uint32_t)st.st_size;
    if (size < sizeof(eh) || size > UEXEC_FILE_MAX)
        return -1;

    fd = fs_open(path);
    if (fd < 0)
        return -1;

    if (fs_read(fd, (char *)&eh, (int)sizeof(eh)) != (int)sizeof(eh))
        goto out;
    if (eh.e_ident[0] != 0x7F || eh.e_ident[1] != 'E' || eh.e_ident[2] != 'L' ||
        eh.e_ident[3] != 'F' || eh.e_ident[4] != 1 || eh.e_ident[5] != 1 ||
        eh.e_type != 2 || eh.e_machine != 3 ||
        eh.e_phentsize != sizeof(uexec_phdr_t) ||
        eh.e_phnum == 0 || eh.e_phnum > UEXEC_MAX_PHDRS)
        goto out;
    if (eh.e_phoff > size || (uint32_t)eh.e_phnum * sizeof(uexec_phdr_t) > size - eh.e_phoff)
        goto out;
    if (fs_seek(fd, eh.e_phoff) < 0 ||
        fs_read(fd, (char *)ph, (int)(eh.e_phnum * sizeof(uexec_phdr_t))) !=
            (int)(eh.e_phnum * sizeof(uexec_phdr_t)))
        goto out;

    img->base = 0xFFFFFFFFu;
    img->end = 0;

    /* pass 1: validate every segment and map its pages */
    for (i = 0; i < eh.e_phnum; i++) {
        uintptr_t va, end, w;

        if (ph[i].p_type != PT_LOAD || ph[i].p_memsz == 0 || seg_skippable(&ph[i]))
            continue;
        end = ph[i].p_vaddr + ph[i].p_memsz;
        if (ph[i].p_vaddr < USER_IMAGE_BASE || end < ph[i].p_vaddr ||
            end > USER_HEAP_START_ || ph[i].p_filesz > ph[i].p_memsz ||
            ph[i].p_offset > size || ph[i].p_filesz > size - ph[i].p_offset)
            goto out;
        pages += ((end - 1u) >> 12) - (ph[i].p_vaddr >> 12) + 1u;
        if (pages > MAX_IMAGE_PAGES)
            goto out;
        if (ph[i].p_vaddr < img->base) img->base = ph[i].p_vaddr;
        if (end > img->end) img->end = end;
        if (eh.e_entry >= ph[i].p_vaddr && eh.e_entry < end && (ph[i].p_flags & PF_X))
            entry_ok = 1;

        w = (ph[i].p_flags & PF_W) ? PAGING_RW : 0u;
        for (va = ph[i].p_vaddr & ~(PAGE_SIZE - 1u); va < end; va += PAGE_SIZE) {
            uint32_t fl = paging_get_flags(dir, va);
            if (!fl) {
                if (map_fresh_page(dir, va, PAGING_USER | w) < 0)
                    goto out;
            } else if (w && !(fl & PAGING_RW)) {
                /* page shared with a read-only segment: it must be writable */
                uintptr_t phys = paging_translate(dir, va) & ~(PAGE_SIZE - 1u);
                paging_unmap(dir, va);
                if (paging_map(dir, va, phys, PAGING_USER | PAGING_RW) < 0) {
                    vmm_free_pages(phys, 1);
                    goto out;
                }
            }
        }
    }
    if (!entry_ok)
        goto out;

    /* pass 2: file contents (the rest of each segment is already zero) */
    for (i = 0; i < eh.e_phnum; i++) {
        uintptr_t va, left, off;

        if (ph[i].p_type != PT_LOAD || ph[i].p_filesz == 0 || seg_skippable(&ph[i]))
            continue;
        if (fs_seek(fd, ph[i].p_offset) < 0)
            goto out;
        va = ph[i].p_vaddr;
        left = ph[i].p_filesz;
        off = 0;
        while (left) {
            uint32_t chunk = PAGE_SIZE - (va & (PAGE_SIZE - 1u));
            if (chunk > left)
                chunk = left;
            if (fs_read(fd, (char *)(uintptr_t)paging_translate(dir, va), (int)chunk) != (int)chunk)
                goto out;
            va += chunk;
            left -= chunk;
            off += chunk;
        }
        (void)off;
    }

    img->entry = eh.e_entry;
    img->esp = build_stack(dir, args);
    if (!img->esp)
        goto out;
    rc = 0;
out:
    fs_close(fd);
    return rc;
}

/* ---------------- spawn ---------------- */
/* A half-built process must disappear completely: nobody will wait for it. */
static void spawn_abort(int pid)
{
    process_set_autoreap(pid, 1);
    process_terminate(pid);
    process_reap_zombies();
}

static int spawn_elf(const char *path, char *const argv[], char *const envp[], int console)
{
    uexec_image_t img;
    page_directory_t *dir;
    process_t *proc = NULL;
    uint32_t flags;
    int pid, slot;

    if (!path || path[0] != '/')
        return -1;
    if (!paging_enabled()) {
        serial_write("[exec] refused: paging is not active in hardware, a user program would run unprotected\n");
        return -1;
    }

    flags = irq_off();
    if (args_from_kernel(&g_args, path, argv, envp) < 0)
        goto fail;

    pid = process_create(NULL, DEFAULT_STACK_SIZE);
    if (pid < 0)
        goto fail;
    for (slot = 0; slot < MAX_PROCESSES; slot++)
        if (g_processes[slot].pid == pid && g_processes[slot].state != PROCESS_UNUSED) {
            proc = &g_processes[slot];
            break;
        }
    if (!proc)
        goto fail;

    dir = vmm_create_page_directory();
    if (!dir) {
        spawn_abort(pid);
        goto fail;
    }
    if (load_elf(path, &g_args, dir, &img) < 0) {
        vmm_destroy_page_directory(dir);
        spawn_abort(pid);
        goto fail;
    }

    proc->page_directory = dir;
    proc->code_start = img.base;
    proc->code_size = img.end - img.base;
    proc->user_code_start = img.base;
    proc->user_stack_start = USER_STACK_TOP;
    proc->user_heap_start = USER_HEAP_START_;
    proc->user_heap_ptr = USER_HEAP_START_;

    proc->regs.cs = GDT_USER_CODE;
    proc->regs.ds = proc->regs.es = proc->regs.fs = proc->regs.gs = GDT_USER_DATA;
    proc->regs.ss = GDT_USER_DATA;
    proc->regs.esp = img.esp;
    proc->regs.eip = img.entry;
    proc->regs.eflags = USER_EFLAGS;

    uconsole_set(slot, console);             /* before it can run its first write */
    for (int i = 0; envp && envp[i]; i++)    /* start where the caller is */
        if (!strncmp(envp[i], "PWD=", 4))
            ufile_set_cwd(slot, envp[i] + 4);
    proc->is_kernel_process = 0;
    proc->is_user_process = 1;               /* last: the scheduler may now run it */
    irq_back(flags);
    return pid;

fail:
    irq_back(flags);
    return -1;
}

int user_process_create_elf(const char *path, char *const argv[], char *const envp[])
{
    return spawn_elf(path, argv, envp, 0);
}

int user_process_create_elf_console(const char *path, char *const argv[], char *const envp[])
{
    return spawn_elf(path, argv, envp, 1);
}

/* ---------------- execve ---------------- */
int user_exec(uint32_t user_path, uint32_t user_argv, uint32_t user_envp)
{
    char path[UEXEC_PATH_MAX];
    uexec_image_t img;
    page_directory_t *dir, *old;
    process_t *proc;
    registers_t *frame;
    uint32_t flags;

    if (g_current_process < 0 || g_current_process >= MAX_PROCESSES)
        return -1;
    proc = &g_processes[g_current_process];
    frame = process_get_syscall_frame();
    if (!proc->is_user_process || !frame || !paging_enabled())
        return -1;
    if (user_copy_string(path, sizeof(path), user_path) <= 0 || path[0] != '/')
        return -1;

    flags = irq_off();
    if (args_from_user(&g_args, path, user_argv, user_envp) < 0)
        goto fail;
    dir = vmm_create_page_directory();
    if (!dir)
        goto fail;
    if (load_elf(path, &g_args, dir, &img) < 0) {
        vmm_destroy_page_directory(dir);
        goto fail;
    }

    /* point of no return: the old image is replaced */
    old = (page_directory_t *)proc->page_directory;
    proc->page_directory = dir;
    proc->code_start = img.base;
    proc->code_size = img.end - img.base;
    proc->user_code_start = img.base;
    proc->user_stack_start = USER_STACK_TOP;
    proc->user_heap_start = USER_HEAP_START_;
    proc->user_heap_ptr = USER_HEAP_START_;
    vmm_switch_page_directory(dir);
    if (old)
        vmm_destroy_page_directory(old);

    frame->edi = frame->esi = frame->ebp = 0;
    frame->ebx = frame->ecx = frame->edx = frame->eax = 0;
    frame->eip = img.entry;
    frame->useresp = img.esp;
    frame->eflags = USER_EFLAGS;
    frame->cs = GDT_USER_CODE;
    frame->ss = GDT_USER_DATA;
    frame->ds = GDT_USER_DATA;
    irq_back(flags);
    return 0;

fail:
    irq_back(flags);
    return -1;
}
