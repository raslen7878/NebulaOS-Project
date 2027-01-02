#ifndef NEBULA_MEM64_H
#define NEBULA_MEM64_H

#include "types.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

#define PAGE_SIZE   4096ull
#define PAGE_WRITE  0x002ull
#define PAGE_USER   0x004ull

/* ---- physical pages (pmm.c); only memory below 4 GB is used ---- */
void     pmm_init(uint32_t mbi);
uint64_t pmm_alloc(void);               /* physical address, 0 if none left */
void     pmm_free(uint64_t phys);
uint64_t pmm_free_count(void);

/* ---- 4-level paging (paging.c) ---- */
void     paging_init(void);             /* makes address 0 fault */
uint64_t *paging_kernel_root(void);
/* 0 on success, -1 if unaligned, already mapped or out of memory */
int      paging_map(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags);
uint64_t paging_unmap(uint64_t *pml4, uint64_t virt);   /* old frame or 0 */
uint64_t paging_lookup(uint64_t *pml4, uint64_t virt);  /* physical or 0 */

/* ---- kernel heap (kheap.c) ---- */
void  *kmalloc(size_t n);               /* 16-byte aligned, NULL on failure */
void   kfree(void *p);
size_t kheap_used(void);                /* bytes in live blocks */

#endif
