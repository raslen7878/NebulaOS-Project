/*
 *  Checks of the memory code, run at every boot while the port is young.
 */
#include "k64.h"
#include "mem.h"

#define CHECK(x) do { if (!(x)) { print("[x86_64] memory test FAILED: " #x "\r\n"); return 0; } } while (0)
#define SLOTS 64

static int pages_and_mappings(void)
{
    const uint64_t va = 0x0000200000000000ull;
    uint64_t *root = paging_kernel_root();
    uint64_t a = pmm_alloc(), b = pmm_alloc(), before;

    CHECK(a && b && a != b);
    CHECK(paging_lookup(root, va) == 0);
    CHECK(paging_map(root, va, a, PAGE_WRITE) == 0);
    CHECK(paging_map(root, va, b, PAGE_WRITE) == -1);   /* already mapped */
    CHECK(paging_lookup(root, va + 8) == a + 8);
    *(volatile uint64_t *)(uintptr_t)va = 0x1122334455667788ull;
    CHECK(*(volatile uint64_t *)(uintptr_t)a == 0x1122334455667788ull);
    CHECK(paging_unmap(root, va) == a);
    CHECK(paging_lookup(root, va) == 0);
    *(volatile uint64_t *)(uintptr_t)b = 7;             /* remap: no stale TLB */
    CHECK(paging_map(root, va, b, PAGE_WRITE) == 0);
    CHECK(*(volatile uint64_t *)(uintptr_t)va == 7);
    CHECK(paging_unmap(root, va) == b);

    before = pmm_free_count();
    pmm_free(a);
    pmm_free(b);
    pmm_free(b);                                        /* ignored */
    CHECK(pmm_free_count() == before + 2);
    return 1;
}

static int heap(void)
{
    static unsigned char *p[SLOTS];
    static size_t len[SLOTS];
    uint32_t r = 12345;
    size_t i, k, j;

    for (i = 0; i < 4000; i++) {
        r = r * 1103515245u + 12345u;
        k = (r >> 16) % SLOTS;
        if (p[k]) {
            for (j = 0; j < len[k]; j++)
                CHECK(p[k][j] == (unsigned char)k);
            kfree(p[k]);
            p[k] = NULL;
        } else {
            len[k] = 1 + r % 9000;
            p[k] = kmalloc(len[k]);
            CHECK(p[k] && (uintptr_t)p[k] % 16 == 0);
            for (j = 0; j < len[k]; j++)
                p[k][j] = (unsigned char)k;
        }
    }
    for (k = 0; k < SLOTS; k++) {
        kfree(p[k]);
        p[k] = NULL;
    }
    CHECK(kheap_used() == 0);
    CHECK(kmalloc(0) == NULL);
    CHECK(kmalloc((size_t)-1) == NULL);
    return 1;
}

int memory_test(void)
{
    return pages_and_mappings() && heap();
}
