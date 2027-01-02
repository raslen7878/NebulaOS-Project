#ifndef NEBULA_MEM64_H
#define NEBULA_MEM64_H

#include "types.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

#define PAGE_SIZE   4096ull
#define PAGE_WRITE  0x002ull
#define PAGE_USER   0x004ull

/* PML4 slots every address space shares */
#define HEAP_BASE   0x0000100000000000ull
#define STACK_BASE  0x0000300000000000ull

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

/* address spaces: the kernel's tables plus a private user slot */
uint64_t *paging_new_space(void);       /* NULL if out of memory */
void      paging_destroy_space(uint64_t *space);    /* frees user pages too */
uint64_t *paging_clone_space(uint64_t *space);      /* copies user pages */
void      paging_allow_write(uint64_t *space, uint64_t virt);
/* may ring 3 read (or write) all of [addr, addr+len)? */
int       paging_user_ok(uint64_t *space, uint64_t addr, uint64_t len, int write);

/* ---- kernel heap (kheap.c) ---- */
void  *kmalloc(size_t n);               /* 16-byte aligned, NULL on failure */
void   kfree(void *p);
size_t kheap_used(void);                /* bytes in live blocks */

#endif
