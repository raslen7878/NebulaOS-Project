/*
 * NebulaOS early kernel heap.
 *
 * The public allocator API stays stable, while freed blocks are reusable and
 * adjacent free blocks are coalesced to reduce fragmentation.
 */

#include "../include/types.h"
#include "../include/string.h"
#include <stdint.h>

#define KERNEL_HEAP_SIZE (16u * 1024u * 1024u)
#define HEAP_ALIGNMENT 16u
#define HEAP_BLOCK_MAGIC 0x4E42484Du /* "NBHM" */

typedef struct heap_block {
    uint32_t size;                 /* payload size, excluding this header */
    struct heap_block *prev;
    struct heap_block *next;
    uint32_t magic;
    uint32_t is_free;
    uint32_t reserved[3];          /* keep every header 16-byte aligned */
} heap_block_t;

#define HEAP_HEADER_SIZE ((uint32_t)sizeof(heap_block_t))

static uint8_t g_kernel_heap[KERNEL_HEAP_SIZE] __attribute__((aligned(16)));
static heap_block_t *g_first_block;
static uint32_t g_heap_size = KERNEL_HEAP_SIZE;
static int g_heap_initialized;

/* Preserve the caller's interrupt state while changing allocator metadata.
   NebulaOS currently runs this heap on one CPU. */
static uint32_t allocator_lock(void)
{
    uint32_t flags;
    __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static void allocator_unlock(uint32_t flags)
{
    if (flags & 0x200u)
        __asm__ volatile("sti" ::: "memory");
}

static uint32_t align_size(uint32_t size)
{
    if (size > 0xFFFFFFFFu - (HEAP_ALIGNMENT - 1u))
        return 0;
    return (size + HEAP_ALIGNMENT - 1u) & ~(HEAP_ALIGNMENT - 1u);
}

static int block_in_heap(const heap_block_t *block)
{
    uintptr_t p = (uintptr_t)block;
    uintptr_t start = (uintptr_t)g_kernel_heap;
    uintptr_t end = start + sizeof(g_kernel_heap);
    return p >= start && p <= end - HEAP_HEADER_SIZE &&
           ((p - start) & (HEAP_ALIGNMENT - 1u)) == 0u &&
           block->magic == HEAP_BLOCK_MAGIC;
}

static heap_block_t *block_from_payload(void *ptr)
{
    uintptr_t p, start, end;
    heap_block_t *block;
    if (!ptr)
        return 0;
    p = (uintptr_t)ptr;
    start = (uintptr_t)g_kernel_heap;
    end = start + sizeof(g_kernel_heap);
    if (p < start + HEAP_HEADER_SIZE || p >= end ||
        ((p - start - HEAP_HEADER_SIZE) & (HEAP_ALIGNMENT - 1u)) != 0u)
        return 0;
    block = (heap_block_t *)(p - HEAP_HEADER_SIZE);
    return block_in_heap(block) && !block->is_free ? block : 0;
}

static void split_block(heap_block_t *block, uint32_t wanted)
{
    uint32_t remainder;
    heap_block_t *tail;
    if (block->size < wanted)
        return;
    remainder = block->size - wanted;
    if (remainder < HEAP_HEADER_SIZE + HEAP_ALIGNMENT)
        return;
    tail = (heap_block_t *)((uint8_t *)block + HEAP_HEADER_SIZE + wanted);
    tail->size = remainder - HEAP_HEADER_SIZE;
    tail->prev = block;
    tail->next = block->next;
    tail->magic = HEAP_BLOCK_MAGIC;
    tail->is_free = 1u;
    memset(tail->reserved, 0, sizeof(tail->reserved));
    if (tail->next && block_in_heap(tail->next))
        tail->next->prev = tail;
    block->next = tail;
    block->size = wanted;
}

static void merge_with_next(heap_block_t *block)
{
    heap_block_t *next = block->next;
    if (!next || !block_in_heap(next) || !next->is_free)
        return;
    block->size += HEAP_HEADER_SIZE + next->size;
    block->next = next->next;
    if (block->next && block_in_heap(block->next))
        block->next->prev = block;
    next->magic = 0;
}

static void release_block(heap_block_t *block)
{
    block->is_free = 1u;
    merge_with_next(block);
    if (block->prev && block_in_heap(block->prev) && block->prev->is_free) {
        block = block->prev;
        merge_with_next(block);
    }
}

void memory_init(void)
{
    heap_block_t *first;
    memset(g_kernel_heap, 0, sizeof(g_kernel_heap));
    g_heap_size = KERNEL_HEAP_SIZE;
    first = (heap_block_t *)g_kernel_heap;
    first->size = KERNEL_HEAP_SIZE - HEAP_HEADER_SIZE;
    first->prev = 0;
    first->next = 0;
    first->magic = HEAP_BLOCK_MAGIC;
    first->is_free = 1u;
    memset(first->reserved, 0, sizeof(first->reserved));
    g_first_block = first;
    g_heap_initialized = 1;
}

void *kmalloc(uint32_t size)
{
    uint32_t aligned, flags;
    heap_block_t *block;
    void *result = 0;
    if (!size)
        return 0;
    if (!g_heap_initialized)
        memory_init();
    aligned = align_size(size);
    if (!aligned)
        return 0;
    flags = allocator_lock();
    for (block = g_first_block; block && block_in_heap(block); block = block->next) {
        if (!block->is_free || block->size < aligned)
            continue;
        split_block(block, aligned);
        block->is_free = 0u;
        result = (uint8_t *)block + HEAP_HEADER_SIZE;
        break;
    }
    allocator_unlock(flags);
    return result;
}

void kfree(void *ptr)
{
    uint32_t flags;
    heap_block_t *block;
    if (!ptr || !g_heap_initialized)
        return;
    flags = allocator_lock();
    block = block_from_payload(ptr);
    if (block)
        release_block(block);
    allocator_unlock(flags);
}

void *kcalloc(uint32_t count, uint32_t size)
{
    uint32_t total_size;
    void *ptr;
    if (count && size > 0xFFFFFFFFu / count)
        return 0;
    total_size = count * size;
    ptr = kmalloc(total_size);
    if (ptr)
        memset(ptr, 0, total_size);
    return ptr;
}

void *krealloc(void *ptr, uint32_t new_size)
{
    uint32_t aligned, old_size, copy_size, flags;
    heap_block_t *block;
    void *new_ptr;
    if (!ptr)
        return kmalloc(new_size);
    if (!new_size) {
        kfree(ptr);
        return 0;
    }
    aligned = align_size(new_size);
    if (!aligned)
        return 0;
    if (!g_heap_initialized)
        return 0;
    flags = allocator_lock();
    block = block_from_payload(ptr);
    if (!block) {
        allocator_unlock(flags);
        return 0;
    }
    old_size = block->size;
    if (aligned <= old_size) {
        split_block(block, aligned);
        if (block->next && block_in_heap(block->next) && block->next->is_free)
            merge_with_next(block->next);
        allocator_unlock(flags);
        return ptr;
    }
    if (block->next && block_in_heap(block->next) && block->next->is_free &&
        block->size + HEAP_HEADER_SIZE + block->next->size >= aligned) {
        merge_with_next(block);
        split_block(block, aligned);
        allocator_unlock(flags);
        return ptr;
    }
    allocator_unlock(flags);

    new_ptr = kmalloc(new_size);
    if (!new_ptr)
        return 0;
    copy_size = old_size < new_size ? old_size : new_size;
    memcpy(new_ptr, ptr, copy_size);
    kfree(ptr);
    return new_ptr;
}

void memory_get_usage(uint32_t *allocated, uint32_t *free_bytes,
                      uint32_t *heap_size)
{
    uint32_t used = 0, free_space = 0, flags;
    heap_block_t *block;
    if (!g_heap_initialized)
        memory_init();
    flags = allocator_lock();
    for (block = g_first_block; block && block_in_heap(block); block = block->next) {
        if (block->is_free)
            free_space += block->size;
        else
            used += block->size;
    }
    allocator_unlock(flags);
    if (allocated) *allocated = used;
    if (free_bytes) *free_bytes = free_space;
    if (heap_size) *heap_size = g_heap_size;
}
