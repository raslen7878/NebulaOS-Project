/*
 *  Physical page allocator: one bit per 4 KB page below 4 GB (the part boot.S
 *  identity maps). A page is free only if the loader's memory map says so.
 */
#include "k64.h"
#include "mem.h"
#include "multiboot.h"

#define MAX_PAGES 0x100000ull           /* 4 GB */

struct mmap_entry {
    uint32_t size;                      /* of the rest of the entry */
    uint64_t addr, len;
    uint32_t type;                      /* 1 = usable RAM */
} __attribute__((packed));

extern char kernel_start[], kernel_end[];         /* kernel image, from linker.ld */

static uint64_t used[MAX_PAGES / 64];   /* 1 = taken */
static uint64_t free_pages, hint;

static void set_used(uint64_t page)
{
    if (!(used[page / 64] & 1ull << page % 64)) {
        used[page / 64] |= 1ull << page % 64;
        free_pages--;
    }
}

static void set_free(uint64_t page)
{
    if (used[page / 64] & 1ull << page % 64) {
        used[page / 64] &= ~(1ull << page % 64);
        free_pages++;
    }
}

static void reserve(uint64_t addr, uint64_t len)
{
    uint64_t p;

    for (p = addr / PAGE_SIZE; p < (addr + len + PAGE_SIZE - 1) / PAGE_SIZE; p++)
        if (p < MAX_PAGES)
            set_used(p);
}

void pmm_init(uint32_t mbi)
{
    const multiboot_info_t *info = (const multiboot_info_t *)(uintptr_t)mbi;
    uint64_t at, end, i, p;

    for (i = 0; i < MAX_PAGES / 64; i++)
        used[i] = ~0ull;

    if (info->flags & MULTIBOOT_INFO_FLAG_MMAP) {
        at = info->mmap_addr;
        end = at + info->mmap_length;
        while (at < end) {
            const struct mmap_entry *e = (const struct mmap_entry *)(uintptr_t)at;
            if (e->type == 1)           /* whole pages inside the region only */
                for (p = (e->addr + PAGE_SIZE - 1) / PAGE_SIZE;
                     p < (e->addr + e->len) / PAGE_SIZE && p < MAX_PAGES; p++)
                    set_free(p);
            at += e->size + 4;
        }
    }

    reserve(0, 0x100000);               /* BIOS, video memory */
    reserve((uintptr_t)kernel_start, (uintptr_t)(kernel_end - kernel_start));
    reserve(mbi, sizeof(*info));
    if (info->flags & MULTIBOOT_INFO_FLAG_MMAP)
        reserve(info->mmap_addr, info->mmap_length);
    if (info->flags & MULTIBOOT_INFO_FLAG_CMDLINE) {
        const char *s = (const char *)(uintptr_t)info->cmdline;
        for (i = 0; s[i]; i++)
            ;
        reserve(info->cmdline, i + 1);
    }
    if (info->flags & MULTIBOOT_INFO_FLAG_MODULES) {
        const multiboot_module_t *m =
            (const multiboot_module_t *)(uintptr_t)info->mods_addr;
        reserve(info->mods_addr, info->mods_count * sizeof(*m));
        for (i = 0; i < info->mods_count; i++)
            reserve(m[i].mod_start, m[i].mod_end - m[i].mod_start);
    }
}

static uint64_t pmm_alloc_locked(void)
{
    uint64_t n, w, bit;

    for (n = 0; n < MAX_PAGES / 64; n++) {
        w = (hint + n) % (MAX_PAGES / 64);
        if (used[w] != ~0ull) {
            bit = (uint64_t)__builtin_ctzll(~used[w]);
            set_used(w * 64 + bit);
            hint = w;
            return (w * 64 + bit) * PAGE_SIZE;
        }
    }
    return 0;
}

uint64_t pmm_alloc(void)
{
    uint64_t flags = irq_save();
    uint64_t r = pmm_alloc_locked();

    irq_restore(flags);
    return r;
}

static void pmm_free_locked(uint64_t phys)
{
    if (phys >= 0x100000 && phys / PAGE_SIZE < MAX_PAGES && !(phys % PAGE_SIZE))
        set_free(phys / PAGE_SIZE);
}

void pmm_free(uint64_t phys)
{
    uint64_t flags = irq_save();

    pmm_free_locked(phys);
    irq_restore(flags);
}

uint64_t pmm_free_count(void)
{
    return free_pages;
}
