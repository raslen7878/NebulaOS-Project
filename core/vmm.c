/*
 * Improved Virtual Memory Manager
 * - Simple frame bitmap allocator
 * - Basic page table creation, mapping, cloning
 * Note: This is a pragmatic implementation to restore functionality
 * for user-space allocation and page-fault handling; it is not a
 * production-ready VMM.
 */

#include "vmm.h"
#include "types.h"
#include "process.h"
#include "string.h"
#include "multiboot.h"
#include "paging.h"
#include "serial.h"
#include <stdint.h>
#include <stddef.h>

/* x86 non-PAE can address physical frames below 4 GiB. */
#define VMM_MAX_FRAMES       0x100000u
#define VMM_BITMAP_BYTES     (VMM_MAX_FRAMES / 8u)
#define VMM_MAX_PHYS_BYTES   0x100000000ull

static uint8_t g_frame_bitmap[VMM_BITMAP_BYTES]; /* 1 = reserved/allocated */
static uint8_t g_frame_usable[VMM_BITMAP_BYTES];  /* 1 = usable RAM */
static uint32_t g_max_frame;
static uint32_t g_free_pages;
static uint32_t g_allocated_pages;
static uint32_t g_search_hint;
static int g_vmm_initialized;
static uint32_t g_total_pages;
static page_directory_t *g_current_dir;   /* defined below */

typedef struct __attribute__((packed)) {
    uint32_t size;
    uint64_t base;
    uint64_t length;
    uint32_t type;
} multiboot_mmap_entry_t;

static inline void frame_set(uintptr_t frame)
{
    g_frame_bitmap[frame >> 3] |= (uint8_t)(1u << (frame & 7u));
}

static inline void frame_clear(uintptr_t frame)
{
    g_frame_bitmap[frame >> 3] &= (uint8_t)~(1u << (frame & 7u));
}

static inline int frame_test(const uint8_t *map, uintptr_t frame)
{
    return (map[frame >> 3] >> (frame & 7u)) & 1u;
}

static void mark_usable_range(uint64_t base, uint64_t length)
{
    uint64_t end;
    uintptr_t first, last, frame;
    if (!length || base >= VMM_KERNEL_RAM_LIMIT)
        return;
    end = base + length;
    if (end < base || end > VMM_KERNEL_RAM_LIMIT)
        end = VMM_KERNEL_RAM_LIMIT;     /* RAM above 1 GB is not usable (user window) */
    first = (uint32_t)((base + PAGE_SIZE - 1u) / PAGE_SIZE);
    last = (uint32_t)(end / PAGE_SIZE); /* exclusive: count only whole pages */
    if (last > VMM_MAX_FRAMES) last = VMM_MAX_FRAMES;
    if (first >= last) return;
    for (frame = first; frame < last; ++frame) {
        if (!frame_test(g_frame_usable, frame)) {
            g_frame_usable[frame >> 3] |= (uint8_t)(1u << (frame & 7u));
            frame_clear(frame);
            ++g_free_pages;
        }
    }
    if (last > g_max_frame) g_max_frame = last;
}

static void reserve_range(uint64_t base, uint64_t length)
{
    uint64_t end;
    uintptr_t first, last, frame;
    if (!length || base >= VMM_MAX_PHYS_BYTES)
        return;
    end = base + length;
    if (end < base || end > VMM_MAX_PHYS_BYTES)
        end = VMM_MAX_PHYS_BYTES;
    first = (uint32_t)(base / PAGE_SIZE);
    last = (uint32_t)((end + PAGE_SIZE - 1u) / PAGE_SIZE);
    if (last > VMM_MAX_FRAMES) last = VMM_MAX_FRAMES;
    for (frame = first; frame < last; ++frame) {
        if (frame_test(g_frame_usable, frame)) {
            g_frame_usable[frame >> 3] &= (uint8_t)~(1u << (frame & 7u));
            if (!frame_test(g_frame_bitmap, frame) && g_free_pages)
                --g_free_pages;
        }
        frame_set(frame);
    }
}

static void reserve_c_string(uint32_t address)
{
    if (address)
        reserve_range(address,
            (uint64_t)strlen((const char *)(uintptr_t)address) + 1u);
}

static int import_multiboot_map(const multiboot_info_t *info)
{
    uint32_t offset = 0;
    int entries = 0;
    const uint8_t *map;
    if (!(info->flags & MULTIBOOT_INFO_FLAG_MMAP) || !info->mmap_addr ||
        !info->mmap_length)
        return 0;
    map = (const uint8_t *)(uintptr_t)info->mmap_addr;
    while (offset + sizeof(uint32_t) <= info->mmap_length) {
        const multiboot_mmap_entry_t *entry;
        uint32_t entry_size;
        memcpy(&entry_size, map + offset, sizeof(entry_size));
        if (entry_size < 20u || entry_size >
            info->mmap_length - offset - sizeof(uint32_t))
            break;
        entry = (const multiboot_mmap_entry_t *)(map + offset);
        if (entry->type == 1u && entry->length) {
            mark_usable_range(entry->base, entry->length);
            ++entries;
        }
        offset += sizeof(uint32_t) + entry_size;
    }
    return entries;
}

static void reserve_boot_data(const multiboot_info_t *info)
{
    uint32_t i;
    if (!info) return;
    reserve_range(multiboot_info_addr(), sizeof(*info));
    if ((info->flags & MULTIBOOT_INFO_FLAG_MMAP) && info->mmap_length)
        reserve_range(info->mmap_addr, info->mmap_length);
    if (info->flags & MULTIBOOT_INFO_FLAG_CMDLINE)
        reserve_c_string(info->cmdline);
    if (info->boot_loader_name)
        reserve_c_string(info->boot_loader_name);
    if ((info->flags & MULTIBOOT_INFO_FLAG_MODULES) && info->mods_addr &&
        info->mods_count && info->mods_count <= 1024u) {
        const multiboot_module_t *modules =
            (const multiboot_module_t *)(uintptr_t)info->mods_addr;
        reserve_range(info->mods_addr,
                      (uint64_t)info->mods_count * sizeof(*modules));
        for (i = 0; i < info->mods_count; ++i) {
            if (modules[i].mod_end > modules[i].mod_start)
                reserve_range(modules[i].mod_start,
                              modules[i].mod_end - modules[i].mod_start);
            reserve_c_string(modules[i].string);
        }
    }
    if ((info->flags & MULTIBOOT_INFO_FLAG_FRAMEBUFFER) &&
        info->framebuffer_addr < VMM_MAX_PHYS_BYTES &&
        info->framebuffer_pitch && info->framebuffer_height)
        reserve_range(info->framebuffer_addr,
                      (uint64_t)info->framebuffer_pitch * info->framebuffer_height);
}

static int find_run(uintptr_t start, uintptr_t end, uint32_t count,
                    uint32_t *result)
{
    uintptr_t frame, run_start = 0, run = 0;
    for (frame = start; frame < end; ++frame) {
        if (frame_test(g_frame_usable, frame) && !frame_test(g_frame_bitmap, frame)) {
            if (!run) run_start = frame;
            if (++run == count) {
                *result = run_start;
                return 1;
            }
        } else {
            run = 0;
        }
    }
    return 0;
}

int vmm_init(void)
{
    const multiboot_info_t *info;
    extern uint8_t _end;
    int map_entries = 0;
    if (g_vmm_initialized) return 0;
    memset(g_frame_bitmap, 0xFF, sizeof(g_frame_bitmap));
    memset(g_frame_usable, 0, sizeof(g_frame_usable));
    g_max_frame = g_free_pages = g_allocated_pages = g_search_hint = 0;
    info = multiboot_info();
    if (info)
        map_entries = import_multiboot_map(info);
    if (!map_entries && info && (info->flags & MULTIBOOT_INFO_FLAG_MEM) &&
        info->mem_upper)
        mark_usable_range(0x100000u, (uint64_t)info->mem_upper * 1024u);
    g_total_pages = g_free_pages;       /* before anything is reserved */
    if (!g_free_pages) {
        serial_write_line("[vmm] no usable memory map; allocator disabled");
        return -1;
    }

    reserve_range(0, 0x100000u);
    reserve_range(0x100000u, (uint64_t)(uintptr_t)&_end - 0x100000u);
    reserve_boot_data(info);
    g_search_hint = 0x100000u / PAGE_SIZE;
    if (g_search_hint >= g_max_frame) g_search_hint = 0;
    g_vmm_initialized = 1;
    serial_write("[vmm] free physical pages: ");
    serial_write_dec(g_free_pages);
    serial_write_line("");
    return 0;
}

uintptr_t vmm_alloc_pages(uint32_t num_pages)
{
    uint32_t first, i, hint;
    if (!g_vmm_initialized || !num_pages || num_pages > g_free_pages)
        return 0;
    hint = g_search_hint < g_max_frame ? g_search_hint : 0;
    if (!find_run(hint, g_max_frame, num_pages, &first) &&
        !find_run(0, hint, num_pages, &first))
        return 0;
    for (i = 0; i < num_pages; ++i)
        frame_set(first + i);
    g_free_pages -= num_pages;
    g_allocated_pages += num_pages;
    g_search_hint = first + num_pages;
    if (g_search_hint >= g_max_frame) g_search_hint = 0;
    return first * PAGE_SIZE;
}

void vmm_free_pages(uintptr_t addr, uint32_t num_pages)
{
    uint32_t first, i;
    if (!g_vmm_initialized || !addr || !num_pages ||
        (addr & (PAGE_SIZE - 1u)))
        return;
    first = addr / PAGE_SIZE;
    if (first >= g_max_frame || num_pages > g_max_frame - first)
        return;
    for (i = 0; i < num_pages; ++i) {
        uintptr_t frame = first + i;
        if (frame_test(g_frame_usable, frame) && frame_test(g_frame_bitmap, frame)) {
            frame_clear(frame);
            ++g_free_pages;
            if (g_allocated_pages) --g_allocated_pages;
            if (frame < g_search_hint) g_search_hint = frame;
        }
    }
}

/* Helpers */
static inline uint32_t pd_index(uintptr_t va) { return va >> 22; }
static inline uint32_t pt_index(uintptr_t va) { return (va >> 12) & 0x3FF; }

page_directory_t *vmm_create_page_directory(void)
{
    if (paging_enabled())
        return paging_create_address_space();
    uintptr_t phys = vmm_alloc_pages(1);
    if (!phys) return NULL;
    page_directory_t *dir = (page_directory_t *)(uintptr_t)phys;
    memset(dir, 0, sizeof(page_directory_t));
    return dir;
}

void vmm_destroy_page_directory(page_directory_t *dir)
{
    if (!dir) return;
    if (paging_enabled()) {
        if (dir == g_current_dir)
            g_current_dir = NULL;
        paging_destroy_address_space(dir);
        return;
    }
    /* free underlying page tables */
    for (int i = 0; i < 1024; ++i) {
        if (dir->entries[i].present) {
            uint32_t pt_phys = dir->entries[i].frame_addr << PAGE_SHIFT;
            vmm_free_pages(pt_phys, 1);
        }
    }
    vmm_free_pages((uint32_t)(uintptr_t)dir, 1);
}

static page_directory_t *g_current_dir = NULL;

/* With paging on, "no directory selected" means the kernel directory. */
static page_directory_t *cur_dir(void)
{
    if (g_current_dir)
        return g_current_dir;
    return paging_enabled() ? paging_kernel_directory() : NULL;
}

void vmm_switch_page_directory(page_directory_t *dir)
{
    g_current_dir = dir;
    if (paging_enabled()) {
        paging_switch(dir);
        return;
    }
#if defined(__i386__)
    if (dir) {
        uint32_t cr3 = (uint32_t)(uintptr_t)dir;
        __asm__ volatile ("mov %0, %%cr3" :: "r"(cr3));
    }
#endif
}

void *vmm_get_current_page_directory(void)
{
    return (void *)cur_dir();
}

int vmm_map_page(uintptr_t virtual_addr, uintptr_t physical_addr, uint32_t flags)
{
    if (paging_enabled())
        return paging_map(cur_dir(), virtual_addr, physical_addr, flags);
    if (!g_current_dir) return -1;
    uint32_t pdi = pd_index(virtual_addr);
    uint32_t pti = pt_index(virtual_addr);
    page_dir_entry_t *pde = &g_current_dir->entries[pdi];
    page_table_t *pt;
    if (!pde->present) {
        uintptr_t new_pt_phys = vmm_alloc_pages(1);
        if (!new_pt_phys) return -1;
        pde->present = 1;
        pde->rw = 1;
        pde->user = 1;
        pde->frame_addr = new_pt_phys >> PAGE_SHIFT;
        pt = (page_table_t *)(uintptr_t)new_pt_phys;
        memset(pt, 0, sizeof(page_table_t));
    } else {
        pt = (page_table_t *)(uintptr_t)(pde->frame_addr << PAGE_SHIFT);
    }
    page_table_entry_t *pte = &pt->entries[pti];
    pte->present = 1;
    pte->rw = (flags & VMM_FLAG_RW) ? 1 : 0;
    pte->user = (flags & VMM_FLAG_USER) ? 1 : 0;
    pte->frame_addr = physical_addr >> PAGE_SHIFT;
    return 0;
}

int vmm_unmap_page(uintptr_t virtual_addr)
{
    if (paging_enabled())
        return paging_unmap(cur_dir(), virtual_addr);
    if (!g_current_dir) return -1;
    uint32_t pdi = pd_index(virtual_addr);
    uint32_t pti = pt_index(virtual_addr);
    page_dir_entry_t *pde = &g_current_dir->entries[pdi];
    if (!pde->present) return -1;
    page_table_t *pt = (page_table_t *)(uintptr_t)(pde->frame_addr << PAGE_SHIFT);
    page_table_entry_t *pte = &pt->entries[pti];
    if (!pte->present) return -1;
    pte->present = 0;
    return 0;
}

int vmm_map_region(uintptr_t virtual_addr, uintptr_t physical_addr, uint32_t size, uint32_t flags)
{
    uint32_t pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    for (uint32_t i = 0; i < pages; ++i) {
        if (vmm_map_page(virtual_addr + i * PAGE_SIZE, physical_addr + i * PAGE_SIZE, flags) < 0) return -1;
    }
    return 0;
}

int vmm_unmap_region(uintptr_t virtual_addr, uint32_t size)
{
    uint32_t pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    for (uint32_t i = 0; i < pages; ++i) vmm_unmap_page(virtual_addr + i * PAGE_SIZE);
    return 0;
}

uintptr_t vmm_alloc_region(uint32_t size, uint32_t flags)
{
    (void)flags;
    uint32_t pages = (size + PAGE_SIZE - 1) / PAGE_SIZE;
    uintptr_t phys = vmm_alloc_pages(pages);
    return phys;
}

uintptr_t vmm_virtual_to_physical(uintptr_t virtual_addr)
{
    if (paging_enabled())
        return paging_translate(cur_dir(), virtual_addr);
    if (!g_current_dir) return virtual_addr;
    uint32_t pdi = pd_index(virtual_addr);
    uint32_t pti = pt_index(virtual_addr);
    page_dir_entry_t *pde = &g_current_dir->entries[pdi];
    if (!pde->present) return 0;
    page_table_t *pt = (page_table_t *)(uintptr_t)(pde->frame_addr << PAGE_SHIFT);
    page_table_entry_t *pte = &pt->entries[pti];
    if (!pte->present) return 0;
    return (pte->frame_addr << PAGE_SHIFT) | (virtual_addr & (PAGE_SIZE - 1));
}

uint32_t vmm_get_page_flags(uintptr_t virtual_addr)
{
    if (paging_enabled())
        return paging_get_flags(cur_dir(), virtual_addr);
    return VMM_FLAG_PRESENT | VMM_FLAG_RW;
}

int vmm_set_page_permissions(uintptr_t virtual_addr, uint32_t permissions)
{
    if (paging_enabled()) {
        uint32_t *pd = (uint32_t *)cur_dir();
        uint32_t *pt;
        if (!pd || virtual_addr < USER_SPACE_START || virtual_addr >= USER_SPACE_END ||
            !(pd[virtual_addr >> 22] & 1u))
            return -1;
        pt = (uint32_t *)(uintptr_t)(pd[virtual_addr >> 22] & 0xFFFFF000u);
        if (!(pt[(virtual_addr >> 12) & 0x3FFu] & 1u))
            return -1;
        pt[(virtual_addr >> 12) & 0x3FFu] =
            (pt[(virtual_addr >> 12) & 0x3FFu] & ~0x6u) |
            ((permissions & VMM_FLAG_RW) ? 2u : 0u) | ((permissions & VMM_FLAG_USER) ? 4u : 0u);
        __asm__ volatile("invlpg (%0)" :: "r"(virtual_addr) : "memory");
        return 0;
    }
    if (!g_current_dir) return -1;
    uint32_t pdi = pd_index(virtual_addr);
    uint32_t pti = pt_index(virtual_addr);
    page_dir_entry_t *pde = &g_current_dir->entries[pdi];
    if (!pde->present) return -1;
    page_table_t *pt = (page_table_t *)(uintptr_t)(pde->frame_addr << PAGE_SHIFT);
    page_table_entry_t *pte = &pt->entries[pti];
    pte->rw = (permissions & VMM_FLAG_RW) ? 1 : 0;
    pte->user = (permissions & VMM_FLAG_USER) ? 1 : 0;
    return 0;
}

void vmm_page_fault_handler(uintptr_t fault_addr, uint32_t error_code)
{
    (void)fault_addr; (void)error_code;
}

void vmm_print_page_directory(page_directory_t *dir)
{
    (void)dir;
}

void vmm_print_memory_map(void)
{
    serial_write("[vmm] allocated pages: ");
    serial_write_dec(g_allocated_pages);
    serial_write(" free pages: ");
    serial_write_dec(g_free_pages);
    serial_write_line("");
}
uint32_t vmm_get_used_pages(void) { return g_allocated_pages; }
uint32_t vmm_get_free_pages(void) { return g_free_pages; }
uint32_t vmm_get_total_pages(void) { return g_total_pages; }

int vmm_create_process_address_space(int pid)
{
    (void)pid;
    return 0;
}

int vmm_destroy_process_address_space(int pid)
{
    (void)pid;
    return 0;
}

int vmm_clone_address_space(int parent_pid, int child_pid)
{
    (void)parent_pid; (void)child_pid;
    /* Deep clone not implemented fully — fallback: create empty dir */
    page_directory_t *new = vmm_create_page_directory();
    return (new != NULL) ? 0 : -1;
}

uintptr_t vmm_kmalloc(uint32_t size)
{
    return vmm_alloc_pages((size + PAGE_SIZE - 1) / PAGE_SIZE);
}

void vmm_kfree(uintptr_t addr) { (void)addr; }

int vmm_alloc_user_pages(uintptr_t virtual_addr, uint32_t num_pages)
{
    for (uint32_t i = 0; i < num_pages; ++i) {
        uintptr_t phys = vmm_alloc_pages(1);
        if (!phys) return -1;
        memset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
        if (vmm_map_page(virtual_addr + i * PAGE_SIZE, phys, VMM_FLAG_PRESENT | VMM_FLAG_RW | VMM_FLAG_USER) < 0) {
            vmm_free_pages(phys, 1);
            return -1;
        }
    }
    return 0;
}

void vmm_switch_to_user_space(struct process_t *proc)
{
    if (!proc) return;
    if (proc->page_directory) vmm_switch_page_directory((page_directory_t *)proc->page_directory);
}

int vmm_is_page_mapped(uintptr_t addr)
{
    return vmm_virtual_to_physical(addr) != 0;
}

int vmm_is_page_mapped_for_process(struct process_t *proc, uintptr_t addr)
{
    if (!proc || !proc->page_directory) return 0;
    page_directory_t *saved = g_current_dir;
    vmm_switch_page_directory((page_directory_t *)proc->page_directory);
    int res = vmm_is_page_mapped(addr);
    vmm_switch_page_directory(saved);
    return res;
}

int vmm_is_page_writable_for_process(struct process_t *proc, uintptr_t addr)
{
    if (!proc || !proc->page_directory) return 0;
    if (paging_enabled())
        return (paging_get_flags((page_directory_t *)proc->page_directory, addr) & 2u) ? 1 : 0;
    page_directory_t *saved = g_current_dir;
    vmm_switch_page_directory((page_directory_t *)proc->page_directory);
    uintptr_t phys = vmm_virtual_to_physical(addr);
    (void)phys;
    vmm_switch_page_directory(saved);
    return 1;
}

int vmm_alloc_page_on_demand(struct process_t *proc, uintptr_t addr)
{
    if (!proc) return -1;
    uintptr_t phys = vmm_alloc_pages(1);
    if (!phys) return -1;
    memset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
    page_directory_t *saved = g_current_dir;
    vmm_switch_page_directory((page_directory_t *)proc->page_directory);
    int r = vmm_map_page(addr & PAGE_MASK, phys, VMM_FLAG_PRESENT | VMM_FLAG_RW | VMM_FLAG_USER);
    vmm_switch_page_directory(saved);
    if (r != 0) {
        vmm_free_pages(phys, 1);
        return -1;
    }
    return 1;
}

int vmm_swap_in_page(struct process_t *proc, uintptr_t addr)
{
    (void)proc; (void)addr;
    return 0;
}

void *vmm_clone_page_directory(void *page_directory)
{
    if (!page_directory) return NULL;
    if (paging_enabled())
        return (void *)paging_clone_address_space((page_directory_t *)page_directory);
    page_directory_t *orig = (page_directory_t *)page_directory;
    page_directory_t *copy = vmm_create_page_directory();
    if (!copy) return NULL;
    /* shallow copy: just copy entries — page tables are shared for now */
    memcpy(copy, orig, sizeof(page_directory_t));
    return (void *)copy;
}

int vmm_share_page(struct process_t *src_proc, struct process_t *dst_proc, uintptr_t addr)
{
    if (!src_proc || !dst_proc) return 0;
    uintptr_t phys = 0;
    page_directory_t *saved = g_current_dir;
    vmm_switch_page_directory((page_directory_t *)src_proc->page_directory);
    phys = vmm_virtual_to_physical(addr);
    vmm_switch_page_directory((page_directory_t *)dst_proc->page_directory);
    vmm_map_page(addr, phys, VMM_FLAG_PRESENT | VMM_FLAG_RW | VMM_FLAG_USER);
    vmm_switch_page_directory(saved);
    return 1;
}

int vmm_set_page_protection(struct process_t *proc, uintptr_t addr, int protection)
{
    if (!proc || !proc->page_directory) return 0;
    page_directory_t *saved = g_current_dir;
    vmm_switch_page_directory((page_directory_t *)proc->page_directory);
    int res = vmm_set_page_permissions(addr, protection);
    vmm_switch_page_directory(saved);
    return res;
}
