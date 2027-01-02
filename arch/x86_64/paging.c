/*
 *  4-level paging on top of the tables boot.S built (2 MB identity map of
 *  0..4 GB). Table pages come from the PMM, so they are identity mapped and
 *  can be used through their physical address.
 */
#include "k64.h"
#include "mem.h"

#define PRESENT   0x001ull
#define HUGE      0x080ull
#define ADDR_MASK 0x000FFFFFFFFFF000ull

static uint64_t first_table[512] __attribute__((aligned(4096)));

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
    uint64_t cr3;

    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    return table_of(cr3);
}

void paging_init(void)
{
    uint64_t *pd = table_of(table_of(paging_kernel_root()[0])[0]);
    uint64_t i;

    /* replace the first 2 MB page by 4 KB pages and leave page 0 out */
    for (i = 1; i < 512; i++)
        first_table[i] = i * PAGE_SIZE | PRESENT | PAGE_WRITE;
    pd[0] = (uintptr_t)first_table | PRESENT | PAGE_WRITE;
    __asm__ volatile("mov %%cr3, %%rax; mov %%rax, %%cr3" ::: "rax", "memory");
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
