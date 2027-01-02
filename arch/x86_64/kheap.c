/*
 *  Kernel heap: first fit over an address-ordered block list, in its own
 *  virtual range that grows one page at a time. Safe against preemption, not against a second CPU.
 */
#include "k64.h"
#include "mem.h"

#define HEAP_BASE  0x0000100000000000ull
#define HEAP_LIMIT (HEAP_BASE + (1ull << 30))

struct block {
    size_t size;                        /* of the data after this header */
    size_t free;
    struct block *next, *prev;          /* neighbours in memory */
};
_Static_assert(sizeof(struct block) == 32, "keeps data 16-byte aligned");

static struct block *head, *tail;
static uint64_t heap_end = HEAP_BASE;
static size_t in_use;

/* map enough new pages for a block of n data bytes and append it */
static int grow(size_t n)
{
    uint64_t start = heap_end, page;
    struct block *b;

    if (n + sizeof(*b) > HEAP_LIMIT - heap_end)
        return -1;
    while (heap_end - start < n + sizeof(*b)) {
        page = pmm_alloc();
        if (!page || paging_map(paging_kernel_root(), heap_end, page, PAGE_WRITE)) {
            if (page)
                pmm_free(page);
            while (heap_end > start) {  /* give back what this call took */
                heap_end -= PAGE_SIZE;
                pmm_free(paging_unmap(paging_kernel_root(), heap_end));
            }
            return -1;
        }
        heap_end += PAGE_SIZE;
    }
    if (tail && tail->free) {
        tail->size += heap_end - start;
        return 0;
    }
    b = (struct block *)(uintptr_t)start;
    b->size = heap_end - start - sizeof(*b);
    b->free = 1;
    b->next = NULL;
    b->prev = tail;
    if (tail)
        tail->next = b;
    else
        head = b;
    tail = b;
    return 0;
}

static void *kmalloc_locked(size_t n)
{
    struct block *b, *rest;

    if (!n || n > HEAP_LIMIT - HEAP_BASE)
        return NULL;
    n = (n + 15) & ~(size_t)15;

    for (;;) {
        for (b = head; b && !(b->free && b->size >= n); b = b->next)
            ;
        if (b)
            break;
        if (grow(n))
            return NULL;
    }
    if (b->size >= n + sizeof(*b) + 16) {       /* split */
        rest = (struct block *)((char *)(b + 1) + n);
        rest->size = b->size - n - sizeof(*b);
        rest->free = 1;
        rest->prev = b;
        rest->next = b->next;
        if (rest->next)
            rest->next->prev = rest;
        else
            tail = rest;
        b->next = rest;
        b->size = n;
    }
    b->free = 0;
    in_use += b->size;
    return b + 1;
}

void *kmalloc(size_t n)
{
    uint64_t flags = irq_save();
    void *r = kmalloc_locked(n);

    irq_restore(flags);
    return r;
}

/* join b with the block after it if both are free */
static void merge_next(struct block *b)
{
    struct block *n = b->next;

    if (!b->free || !n || !n->free)
        return;
    b->size += sizeof(*n) + n->size;
    b->next = n->next;
    if (b->next)
        b->next->prev = b;
    else
        tail = b;
}

static void kfree_locked(void *p)
{
    struct block *b;

    if (!p)
        return;
    b = (struct block *)p - 1;
    if (b->free) {
        print("[x86_64] kfree: double free ignored\r\n");
        return;
    }
    b->free = 1;
    in_use -= b->size;
    merge_next(b);
    if (b->prev)
        merge_next(b->prev);
}

void kfree(void *p)
{
    uint64_t flags = irq_save();

    kfree_locked(p);
    irq_restore(flags);
}

size_t kheap_used(void)
{
    return in_use;
}
