#include "../include/paging.h"

int paging_enabled(void)
{
    uint32_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    return (cr0 & 0x80000000u) != 0u;
}

page_directory_t *paging_current_directory(void)
{
    return (page_directory_t *)vmm_get_current_page_directory();
}

int paging_map(page_directory_t *directory, uint32_t virtual_address,
               uint32_t physical_address, uint32_t flags)
{
    page_directory_t *previous = paging_current_directory();
    int result;
    if (!directory) return -1;
    vmm_switch_page_directory(directory);
    result = vmm_map_page(virtual_address, physical_address, flags);
    if (previous) vmm_switch_page_directory(previous);
    else vmm_switch_page_directory(0);
    return result;
}

uint32_t paging_translate(page_directory_t *directory, uint32_t virtual_address)
{
    page_directory_t *previous = paging_current_directory();
    uint32_t result;
    if (!directory) return 0u;
    vmm_switch_page_directory(directory);
    result = vmm_virtual_to_physical(virtual_address);
    if (previous) vmm_switch_page_directory(previous);
    else vmm_switch_page_directory(0);
    return result;
}

uint32_t paging_get_flags(page_directory_t *directory, uint32_t virtual_address)
{
    page_directory_t *previous = paging_current_directory();
    uint32_t result;
    if (!directory) return 0u;
    vmm_switch_page_directory(directory);
    result = vmm_get_page_flags(virtual_address);
    if (previous) vmm_switch_page_directory(previous);
    else vmm_switch_page_directory(0);
    return result;
}

int paging_user_range_ok(page_directory_t *directory, uint32_t address,
                         uint32_t length, int write_access)
{
    uint32_t end, page;
    if (!length) return 1;
    if (!directory || address > 0xFFFFFFFFu - (length - 1u)) return 0;
    end = address + length - 1u;
    page = address & PAGE_MASK;
    for (;;) {
        uint32_t pdi = page >> 22;
        uint32_t pti = (page >> PAGE_SHIFT) & 0x3FFu;
        page_dir_entry_t *pde = &directory->entries[pdi];
        page_table_t *table;
        page_table_entry_t *pte;
        if (!pde->present || !pde->user) return 0;
        table = (page_table_t *)(pde->frame_addr << PAGE_SHIFT);
        pte = &table->entries[pti];
        if (!pte->present || !pte->user || (write_access && !pte->rw)) return 0;
        if (page >= (end & PAGE_MASK)) break;
        page += PAGE_SIZE;
    }
    return 1;
}
