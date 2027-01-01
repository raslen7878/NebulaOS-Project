/*
 *  NebulaOS user-memory access (SMEP / SMAP)
 *
 *  SMEP: the kernel can never execute code from a user page.
 *  SMAP: the kernel can never read or write a user page unless it says so
 *        explicitly with uaccess_begin() ... uaccess_end() (stac / clac).
 *
 *  Rule: kernel code never dereferences a user pointer directly.  Use
 *  copy_from_user() / copy_to_user(), or wrap the single access in
 *  uaccess_begin()/uaccess_end() after paging_user_range_ok().
 */
#ifndef NEBULA_UACCESS_H
#define NEBULA_UACCESS_H

extern int g_uaccess_smap;
extern int g_uaccess_smep;

void uaccess_init(void);                                    /* called by paging_init() */
#include "types.h"

int  copy_from_user(void *dst, uintptr_t usrc, unsigned int n);   /* 0 ok, -1 bad range */
int  copy_to_user(uintptr_t udst, const void *src, unsigned int n);

/* stac / clac are written as bytes so an old assembler accepts them */
static inline void uaccess_begin(void)
{
    if (g_uaccess_smap)
        __asm__ volatile(".byte 0x0f, 0x01, 0xcb" ::: "memory", "cc");     /* stac */
}

static inline void uaccess_end(void)
{
    if (g_uaccess_smap)
        __asm__ volatile(".byte 0x0f, 0x01, 0xca" ::: "memory", "cc");     /* clac */
}

#endif
