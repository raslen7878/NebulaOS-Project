/*
 *  NebulaOS paging: kernel identity map + per-process user address spaces.
 *  See include/paging.h for the layout.
 */

#include "../include/paging.h"
#include "../include/gdt.h"
#include "../include/serial.h"
#include "../include/string.h"
#include "../include/uaccess.h"

#define PDE_P    0x001u
#define PDE_RW   0x002u
#define PDE_US   0x004u
#define PDE_PS   0x080u
#define PTE_MASK 0xFFFFF000u

#define USER_PDE_FIRST (USER_SPACE_START >> 22)     /* 256 */
#define USER_PDE_END   (USER_SPACE_END >> 22)       /* 512, exclusive */

static uint32_t g_kernel_pd[1024] __attribute__((aligned(4096)));
static uint32_t g_null_pt[1024] __attribute__((aligned(4096)));
static uint32_t *g_cur_pd;
static int g_enabled;

static inline uint32_t read_cr3(void)
{
    uint32_t v;
    __asm__ volatile("mov %%cr3, %0" : "=r"(v));
    return v;
}

static inline void invlpg(uintptr_t addr)
{
    __asm__ volatile("invlpg (%0)" :: "r"(addr) : "memory");
}

static inline int in_user_range(uintptr_t va)
{
    return va >= USER_SPACE_START && va < USER_SPACE_END;
}

static uint32_t *new_zeroed_page(void)
{
    uintptr_t phys = vmm_alloc_pages(1);
    if (!phys)
        return NULL;
    memset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
    return (uint32_t *)(uintptr_t)phys;
}

#define CR0_PG 0x80000000u
#define CR0_WP 0x00010000u

/* Reads CR0 instead of trusting the flag. Another driver once rewrote CR0 with a 16-bit
 * mask and silently switched paging off while this flag still said "on": user programs then
 * ran on physical addresses with no memory protection at all. If PG is off, nothing may
 * treat paging as available (no user process is started, no page directory is loaded). */
int paging_enabled(void)
{
    uint32_t cr0;
    static int warned_pg, warned_wp;

    if (!g_enabled)
        return 0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    if (!(cr0 & CR0_PG)) {
        if (!warned_pg) {
            warned_pg = 1;
            serial_write("[paging] ERROR: CR0.PG is off (CR0=");
            serial_write_hex(cr0);
            serial_write("). Something cleared it after paging_init(). User mode is disabled.\n");
        }
        return 0;
    }
    if (!(cr0 & CR0_WP)) {             /* the kernel relies on write protection: put it back */
        if (!warned_wp) {
            warned_wp = 1;
            serial_write("[paging] WARNING: CR0.WP was cleared, setting it again\n");
        }
        cr0 |= CR0_WP;
        __asm__ volatile("mov %0, %%cr0" :: "r"(cr0) : "memory");
    }
    return 1;
}

/* Linker symbols: page aligned bounds of kernel .text + .rodata */
extern char __ro_start[], __ro_end[];

#define KPT_COUNT 2                     /* 4KB tables for the first 8 MB */
static uint32_t g_low_pt[KPT_COUNT][1024] __attribute__((aligned(4096)));

/* Split the first 4 MB pages into 4 KB pages and make kernel code read only.
 * CR0.WP makes the missing RW bit apply to ring 0 too. */
extern uint8_t boot_guard[];           /* page under the boot stack */

static int protect_kernel_image(void)
{
    uintptr_t guard = (uintptr_t)boot_guard;
    uint32_t i;
    uintptr_t addr, start = (uintptr_t)__ro_start, end = (uintptr_t)__ro_end;

    if (end > KPT_COUNT * 0x400000u)
        return -1;
    for (i = 0; i < KPT_COUNT * 1024u; i++) {
        addr = i * 4096u;
        g_low_pt[i / 1024][i % 1024] = addr | PDE_P |
            ((addr >= start && addr < end) ? 0 : PDE_RW);
    }
    /* Not present: a stack overflow faults here instead of corrupting memory,
     * and the double-fault task reports it. */
    if (guard < KPT_COUNT * 0x400000u)
        g_low_pt[guard >> 22][(guard >> 12) & 1023u] = 0;
    for (i = 0; i < KPT_COUNT; i++)
        g_kernel_pd[i] = (uintptr_t)g_low_pt[i] | PDE_P | PDE_RW;
    return 0;
}

int paging_init(void)
{
    uint32_t eax, ebx, ecx, edx, cr0, cr4, i;

    if (g_enabled)
        return 0;

    eax = 1;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (!(edx & (1u << 3))) {
        serial_write("[paging] CPU has no PSE, staying in flat mode\n");
        return -1;
    }

    /* identity map everything with 4 MB supervisor pages, except the user window */
    for (i = 0; i < 1024; i++) {
        if (i >= USER_PDE_FIRST && i < USER_PDE_END)
            g_kernel_pd[i] = 0;
        else
            g_kernel_pd[i] = (i << 22) | PDE_P | PDE_RW | PDE_PS;
    }

    if (protect_kernel_image() != 0)
        serial_write("[paging] WARNING: kernel too big, code left writable\n");

    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= (1u << 4);                                   /* PSE */
    __asm__ volatile("mov %0, %%cr4" :: "r"(cr4));
    __asm__ volatile("mov %0, %%cr3" :: "r"((uintptr_t)g_kernel_pd));
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (1u << 31) | (1u << 16);                     /* PG + WP */
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));
    /* flush prefetch queue; we are identity mapped so eip stays valid */
    __asm__ volatile("jmp 1f\n1:");

    g_cur_pd = g_kernel_pd;
    g_enabled = 1;
    tss_set_df_cr3((uintptr_t)g_kernel_pd);

    serial_write("[paging] enabled, kernel identity map 4 GB, user space 1 GB-2 GB\n");
    uaccess_init();
    return 0;
}

/* ------------------------------------------------------------
   SMEP / SMAP
   CPUID.(EAX=7,ECX=0):EBX bit 7 = SMEP, bit 20 = SMAP
   ------------------------------------------------------------ */
void uaccess_init(void)
{
    uint32_t max_leaf, a, b = 0, c, d, cr4;

    __asm__ volatile("cpuid" : "=a"(max_leaf), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
    b = 0;
    if (max_leaf >= 7u)
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7), "c"(0));
    g_uaccess_smep = (b >> 7) & 1u;
    g_uaccess_smap = (b >> 20) & 1u;

    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    if (g_uaccess_smep)
        cr4 |= (1u << 20);
    if (g_uaccess_smap)
        cr4 |= (1u << 21);
    __asm__ volatile("mov %0, %%cr4" :: "r"(cr4) : "memory");
    g_uaccess_smap = g_uaccess_smap;                  /* (set above; clac below needs SMAP, else #UD) */
    uaccess_end();                                    /* clac, only when SMAP exists: start with AC clear */
    (void)a; (void)c; (void)d;

    serial_write(g_uaccess_smep ? "[uaccess] SMEP on\n" : "[uaccess] SMEP not supported by this CPU (QEMU: use -cpu max)\n");
    serial_write(g_uaccess_smap ? "[uaccess] SMAP on\n" : "[uaccess] SMAP not supported by this CPU (QEMU: use -cpu max)\n");
}

int copy_from_user(void *dst, uintptr_t usrc, uint32_t n)
{
    if (!n)
        return 0;
    if (!paging_user_range_ok(paging_current_directory(), usrc, n, 0))
        return -1;
    uaccess_begin();
    memcpy(dst, (const void *)(uintptr_t)usrc, n);
    uaccess_end();
    return 0;
}

int copy_to_user(uintptr_t udst, const void *src, uint32_t n)
{
    if (!n)
        return 0;
    if (!paging_user_range_ok(paging_current_directory(), udst, n, 1))
        return -1;
    uaccess_begin();
    memcpy((void *)(uintptr_t)udst, src, n);
    uaccess_end();
    return 0;
}

page_directory_t *paging_kernel_directory(void)
{
    return (page_directory_t *)g_kernel_pd;
}

page_directory_t *paging_current_directory(void)
{
    return (page_directory_t *)(g_cur_pd ? g_cur_pd : g_kernel_pd);
}

void paging_switch(page_directory_t *dir)
{
    uint32_t *pd = dir ? (uint32_t *)dir : g_kernel_pd;

    if (!g_enabled)
        return;
    g_cur_pd = pd;
    if (read_cr3() != (uintptr_t)pd)
        __asm__ volatile("mov %0, %%cr3" :: "r"((uintptr_t)pd) : "memory");
}

page_directory_t *paging_create_address_space(void)
{
    uint32_t *pd;

    if (!g_enabled)
        return NULL;
    pd = new_zeroed_page();
    if (!pd)
        return NULL;
    memcpy(pd, g_kernel_pd, PAGE_SIZE);    /* kernel part; user PDEs are empty */
    return (page_directory_t *)pd;
}

void paging_destroy_address_space(page_directory_t *dirp)
{
    uint32_t *pd = (uint32_t *)dirp;
    uint32_t i, j;

    if (!pd || pd == g_kernel_pd)
        return;
    if (pd == g_cur_pd)
        paging_switch(NULL);

    for (i = USER_PDE_FIRST; i < USER_PDE_END; i++) {
        uint32_t *pt;
        if (!(pd[i] & PDE_P))
            continue;
        pt = (uint32_t *)(uintptr_t)(pd[i] & PTE_MASK);
        for (j = 0; j < 1024; j++)
            if ((pt[j] & PDE_P) && !(pt[j] & PAGING_SHARED))
                vmm_free_pages(pt[j] & PTE_MASK, 1);
        vmm_free_pages((uintptr_t)pt, 1);
    }
    vmm_free_pages((uintptr_t)pd, 1);
}

page_directory_t *paging_clone_address_space(page_directory_t *srcp)
{
    uint32_t *src = (uint32_t *)srcp;
    uint32_t *dst;
    uint32_t i, j;

    if (!g_enabled || !src)
        return NULL;
    dst = (uint32_t *)paging_create_address_space();
    if (!dst)
        return NULL;

    for (i = USER_PDE_FIRST; i < USER_PDE_END; i++) {
        uint32_t *spt, *dpt;
        if (!(src[i] & PDE_P))
            continue;
        spt = (uint32_t *)(uintptr_t)(src[i] & PTE_MASK);
        dpt = new_zeroed_page();
        if (!dpt)
            goto fail;
        dst[i] = (uintptr_t)dpt | (src[i] & 0xFFFu);     /* table is owned from now on */
        for (j = 0; j < 1024; j++) {
            if (!(spt[j] & PDE_P))
                continue;
            if (spt[j] & PAGING_SHARED) {
                dpt[j] = spt[j];
            } else {
                uintptr_t frame = vmm_alloc_pages(1);
                if (!frame)
                    goto fail;
                memcpy((void *)(uintptr_t)frame, (void *)(uintptr_t)(spt[j] & PTE_MASK), PAGE_SIZE);
                dpt[j] = frame | (spt[j] & 0xFFFu);
            }
        }
    }
    return (page_directory_t *)dst;

fail:
    paging_destroy_address_space((page_directory_t *)dst);
    return NULL;
}

int paging_map(page_directory_t *dirp, uintptr_t virt, uintptr_t phys, uint32_t flags)
{
    uint32_t *pd = (uint32_t *)dirp;
    uint32_t pdi = virt >> 22, pti = (virt >> 12) & 0x3FFu;
    uint32_t *pt;

    if (!g_enabled || !pd || !in_user_range(virt) || (phys & 0xFFFu))
        return -1;

    if (!(pd[pdi] & PDE_P)) {
        pt = new_zeroed_page();
        if (!pt)
            return -1;
        pd[pdi] = (uintptr_t)pt | PDE_P | PDE_RW | PDE_US;
    } else {
        pt = (uint32_t *)(uintptr_t)(pd[pdi] & PTE_MASK);
    }
    if (pt[pti] & PDE_P)
        return -1;                                  /* already mapped */

    pt[pti] = phys | PDE_P
              | ((flags & PAGING_RW) ? PDE_RW : 0)
              | ((flags & PAGING_USER) ? PDE_US : 0)
              | ((flags & PAGING_SHARED) ? PAGING_SHARED : 0);
    if (pd == g_cur_pd)
        invlpg(virt);
    return 0;
}

int paging_unmap(page_directory_t *dirp, uintptr_t virt)
{
    uint32_t *pd = (uint32_t *)dirp;
    uint32_t *pt;
    uint32_t pti = (virt >> 12) & 0x3FFu;

    if (!g_enabled || !pd || !in_user_range(virt) || !(pd[virt >> 22] & PDE_P))
        return -1;
    pt = (uint32_t *)(uintptr_t)(pd[virt >> 22] & PTE_MASK);
    if (!(pt[pti] & PDE_P))
        return -1;
    pt[pti] = 0;
    if (pd == g_cur_pd)
        invlpg(virt);
    return 0;
}

static uint32_t pte_of(page_directory_t *dirp, uintptr_t virt)
{
    uint32_t *pd = (uint32_t *)dirp;
    uint32_t *pt;

    if (!pd || !in_user_range(virt) || !(pd[virt >> 22] & PDE_P))
        return 0;
    pt = (uint32_t *)(uintptr_t)(pd[virt >> 22] & PTE_MASK);
    return pt[(virt >> 12) & 0x3FFu];
}

uintptr_t paging_translate(page_directory_t *dir, uintptr_t virt)
{
    uint32_t pte;

    if (!g_enabled || !dir)
        return virt;
    if (!in_user_range(virt))
        return virt;                                /* kernel range: identity */
    pte = pte_of(dir, virt);
    if (!(pte & PDE_P))
        return 0;
    return (pte & PTE_MASK) | (virt & 0xFFFu);
}

uint32_t paging_get_flags(page_directory_t *dir, uintptr_t virt)
{
    uint32_t pte;

    if (!in_user_range(virt))
        return g_enabled ? (PDE_P | PDE_RW) : 0;
    pte = pte_of(dir, virt);
    return (pte & PDE_P) ? (pte & (PDE_P | PDE_RW | PDE_US)) : 0;
}

int paging_user_range_ok(page_directory_t *dir, uintptr_t virt, uint32_t len, int write)
{
    uintptr_t end, page;

    if (!paging_enabled() || !dir)      /* fail closed: also checks CR0.PG in hardware */
        return 0;
    if (len == 0)
        return 1;
    end = virt + len;
    if (end < virt || virt < USER_SPACE_START || end > USER_SPACE_END)
        return 0;
    for (page = virt & PTE_MASK; page < end; page += PAGE_SIZE) {
        uint32_t pte = pte_of(dir, page);
        if (!(pte & PDE_P) || !(pte & PDE_US))
            return 0;
        if (write && !(pte & PDE_RW))
            return 0;
    }
    return 1;
}

int paging_protect_null_page(void)
{
    uint32_t i;

    if (!g_enabled)
        return -1;
    for (i = 1; i < 1024; i++)
        g_null_pt[i] = (i << 12) | PDE_P | PDE_RW;
    g_null_pt[0] = 0;
    g_kernel_pd[0] = (uintptr_t)g_null_pt | PDE_P | PDE_RW;
    __asm__ volatile("mov %0, %%cr3" :: "r"(read_cr3()) : "memory");
    return 0;
}
