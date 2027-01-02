/*
 *  4-level paging on top of the tables boot.S built (2 MB identity map of
 *  0..4 GB). Table pages come from the PMM, so they are identity mapped and
 *  can be used through their physical address.
 */
#include "k64.h"
#include "mem.h"
#include "syscall.h"

#define USER_SLOT (USER_BASE >> 39 & 511)

#define PRESENT   0x001ull
#define HUGE      0x080ull
#define ADDR_MASK 0x000FFFFFFFFFF000ull

static uint64_t first_table[512] __attribute__((aligned(4096)));
static uint64_t *kernel_root;
static uint64_t *entry_of(uint64_t *table, uint64_t virt, uint64_t flags, int create);

static uint64_t *table_of(uint64_t entry)
{
    return (uint64_t *)(uintptr_t)(entry & ADDR_MASK);
}

static void invalidate(uint64_t virt)
{
    __asm__ volatile("invlpg (%0)" :: "r"(virt) : "memory");
}

uint64_t *paging_kernel_root(void)
{
    return kernel_root;
}

void paging_init(void)
{
    uint64_t *pd;
    uint64_t i, cr3;

    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    kernel_root = table_of(cr3);
    pd = table_of(table_of(kernel_root[0])[0]);

    /* replace the first 2 MB page by 4 KB pages and leave page 0 out */
    for (i = 1; i < 512; i++)
        first_table[i] = i * PAGE_SIZE | PRESENT | PAGE_WRITE;
    pd[0] = (uintptr_t)first_table | PRESENT | PAGE_WRITE;
    __asm__ volatile("mov %%cr3, %%rax; mov %%rax, %%cr3" ::: "rax", "memory");

    /* create these top-level entries now: new spaces copy them once */
    entry_of(kernel_root, HEAP_BASE, 0, 1);
    entry_of(kernel_root, STACK_BASE, 0, 1);
}

/* the page table entry for virt; NULL if absent (and !create) or huge */
static uint64_t *entry_of(uint64_t *table, uint64_t virt, uint64_t flags, int create)
{
    int shift, i;

    for (shift = 39; shift > 12; shift -= 9) {
        uint64_t *e = &table[virt >> shift & 511];

        if (!(*e & PRESENT)) {
            uint64_t page;

            if (!create || !(page = pmm_alloc()))
                return NULL;
            for (i = 0; i < 512; i++)
                ((uint64_t *)(uintptr_t)page)[i] = 0;
            *e = page | PRESENT | PAGE_WRITE;
        }
        if (*e & HUGE)
            return NULL;
        if (create)
            *e |= flags & PAGE_USER;    /* every level must allow user access */
        table = table_of(*e);
    }
    return &table[virt >> 12 & 511];
}

int paging_map(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags)
{
    uint64_t *e;

    if ((virt | phys) % PAGE_SIZE)
        return -1;
    e = entry_of(pml4, virt, flags, 1);
    if (!e || (*e & PRESENT))
        return -1;
    *e = phys | PRESENT | (flags & (PAGE_WRITE | PAGE_USER));
    invalidate(virt);
    return 0;
}

uint64_t paging_unmap(uint64_t *pml4, uint64_t virt)
{
    uint64_t *e = entry_of(pml4, virt, 0, 0);
    uint64_t old;

    if (!e || !(*e & PRESENT))
        return 0;
    old = *e & ADDR_MASK;
    *e = 0;
    invalidate(virt);
    return old;
}

uint64_t paging_lookup(uint64_t *pml4, uint64_t virt)
{
    uint64_t *e = entry_of(pml4, virt, 0, 0);

    return e && (*e & PRESENT) ? (*e & ADDR_MASK) + virt % PAGE_SIZE : 0;
}

uint64_t *paging_new_space(void)
{
    uint64_t *space = (uint64_t *)(uintptr_t)pmm_alloc();
    int i;

    if (!space)
        return NULL;
    for (i = 0; i < 512; i++)
        space[i] = i == USER_SLOT ? 0 : kernel_root[i];
    return space;
}

/* free a table and everything below it; level 0 entries are data pages */
static void free_tree(uint64_t entry, int level)
{
    uint64_t *table = table_of(entry);
    int i;

    for (i = 0; level && i < 512; i++)
        if (table[i] & PRESENT)
            free_tree(table[i], level - 1);
    pmm_free((uintptr_t)table);
}

void paging_destroy_space(uint64_t *space)
{
    if (space[USER_SLOT] & PRESENT)
        free_tree(space[USER_SLOT], 3);
    pmm_free((uintptr_t)space);
}

void paging_allow_write(uint64_t *space, uint64_t virt)
{
    uint64_t *e = entry_of(space, virt, 0, 0);

    if (e && (*e & PRESENT))
        *e |= PAGE_WRITE;
}

int paging_user_ok(uint64_t *space, uint64_t addr, uint64_t len, int write)
{
    uint64_t need = PRESENT | PAGE_USER | (write ? PAGE_WRITE : 0), va;

    if (addr < USER_BASE || addr >= USER_END || len > USER_END - addr)
        return 0;
    for (va = addr & ~(PAGE_SIZE - 1); va < addr + len; va += PAGE_SIZE) {
        uint64_t *e = entry_of(space, va, 0, 0);

        if (!e || (*e & need) != need)
            return 0;
    }
    return 1;
}

/* map a copy of every user page below table into dst */
static int copy_tree(uint64_t *dst, const uint64_t *table, int level, uint64_t virt)
{
    uint64_t i, k, va, page;

    for (i = 0; i < 512; i++) {
        if (!(table[i] & PRESENT))
            continue;
        va = virt | i << (12 + 9 * level);
        if (level) {
            if (copy_tree(dst, table_of(table[i]), level - 1, va))
                return -1;
            continue;
        }
        if (!(page = pmm_alloc()))
            return -1;
        for (k = 0; k < PAGE_SIZE / 8; k++)
            ((uint64_t *)(uintptr_t)page)[k] = table_of(table[i])[k];
        if (paging_map(dst, va, page, table[i] & (PAGE_WRITE | PAGE_USER))) {
            pmm_free(page);
            return -1;
        }
    }
    return 0;
}

uint64_t *paging_clone_space(uint64_t *space)
{
    uint64_t *copy = paging_new_space();

    if (copy && (space[USER_SLOT] & PRESENT) &&
        copy_tree(copy, table_of(space[USER_SLOT]), 2, USER_BASE)) {
        paging_destroy_space(copy);
        return NULL;
    }
    return copy;
}
