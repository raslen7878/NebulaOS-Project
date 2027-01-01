/*
 *  NebulaOS paging
 *
 *  Virtual layout (all processes share the kernel part):
 *
 *    0x00000000 - 0x3FFFFFFF   kernel, identity mapped (virtual == physical),
 *                              supervisor only. All RAM the kernel uses lives
 *                              here, so the physical allocator is limited to
 *                              the first 1 GB (VMM_KERNEL_RAM_LIMIT).
 *    0x40000000 - 0x7FFFFFFF   USER SPACE, a private set of page tables per
 *                              process (4 KB pages).
 *    0x80000000 - 0xFFFFFFFF   kernel, identity mapped: MMIO, framebuffer,
 *                              APIC, PCI BARs. Supervisor only.
 *
 *  The kernel part is built from 4 MB pages (CR4.PSE), so a process page
 *  directory is just a copy of the kernel one plus its own user PDEs.
 */
#ifndef NEBULA_PAGING_H
#define NEBULA_PAGING_H

#include "types.h"
#include "vmm.h"

#define USER_SPACE_START      0x40000000u
#define USER_SPACE_END        0x80000000u     /* exclusive */
#define VMM_KERNEL_RAM_LIMIT  0x40000000u

/* page flag bits as used by paging_map() (same as VMM_FLAG_*) */
#define PAGING_RW      (1u << 1)
#define PAGING_USER    (1u << 2)
/* OS-available PTE bit: frame is shared, never freed with the address space */
#define PAGING_SHARED  (1u << 9)

/* Turn paging on with the kernel identity map. Returns 0, or -1 when the
   CPU has no 4 MB pages (paging then stays off and the kernel runs flat
   exactly as before). Call it after vmm_init(). */
int paging_init(void);
int paging_enabled(void);

page_directory_t *paging_kernel_directory(void);
page_directory_t *paging_current_directory(void);

/* Address spaces */
page_directory_t *paging_create_address_space(void);
void paging_destroy_address_space(page_directory_t *dir);
page_directory_t *paging_clone_address_space(page_directory_t *src);   /* deep copy */
void paging_switch(page_directory_t *dir);                              /* NULL = kernel */

/* Mappings in USER space only (-1 on error, also if already mapped). */
int paging_map(page_directory_t *dir, uintptr_t virt, uintptr_t phys, uint32_t flags);
int paging_unmap(page_directory_t *dir, uintptr_t virt);   /* does not free the frame */

/* Queries. paging_translate returns 0 when unmapped (identity in kernel range). */
uintptr_t paging_translate(page_directory_t *dir, uintptr_t virt);
uint32_t paging_get_flags(page_directory_t *dir, uintptr_t virt);   /* P/RW/US bits, 0 = unmapped */

/* 1 when [virt, virt+len) is entirely user memory mapped (and writable if
   write != 0). Checks the page tables, so it is safe to call before touching
   a user pointer from a syscall. */
int paging_user_range_ok(page_directory_t *dir, uintptr_t virt, uint32_t len, int write);

/* Optional debugging aid: make page 0 not present so NULL dereferences in
   the kernel fault instead of silently reading low memory. */
int paging_protect_null_page(void);

#endif
