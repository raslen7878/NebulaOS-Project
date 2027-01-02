/*
 *  Entry of the 64-bit kernel of the port. Stages 2 and 3: long mode, our own
 *  descriptor tables, exception reports, the timer and memory management.
 *
 *  "crash=pf", "crash=de", "crash=df" or "crash=nl" (NULL pointer) on the command line provokes that
 *  exception after the checks (used by "make test").
 */
#include "k64.h"
#include "mem.h"

_Static_assert(sizeof(void *) == 8 && sizeof(uintptr_t) == 8, "64-bit build");
_Static_assert(sizeof(size_t) == 8 && sizeof(uint64_t) == 8, "type sizes");

/* the two letters after "crash=", or 0 */
static uint16_t crash_request(const uint32_t *mbi)
{
    const char *s, *want;
    int i;

    if (!(mbi[0] & 4u))
        return 0;
    for (s = (const char *)(uintptr_t)mbi[4]; *s; s++) {
        want = "crash=";
        for (i = 0; want[i] && s[i] == want[i]; i++)
            ;
        if (!want[i] && s[i] && s[i + 1])
            return (uint16_t)((uint8_t)s[i] << 8 | (uint8_t)s[i + 1]);
    }
    return 0;
}

static void crash(uint16_t what)
{
    if (what == ('p' << 8 | 'f')) {     /* above the 4 GB we mapped */
        *(volatile uint64_t *)0x100000000ull = 1;
    } else if (what == ('d' << 8 | 'e')) {
        __asm__ volatile("xorl %edx, %edx; movl $1, %eax; xorl %ecx, %ecx; divl %ecx");
    } else if (what == ('n' << 8 | 'l')) {
        volatile uint64_t *volatile null = 0;
        *null = 1;
    } else if (what == ('d' << 8 | 'f')) {
        /* unusable stack: the page fault cannot be delivered */
        __asm__ volatile("movabsq $0x200000000, %rsp; pushq $0");
    }
}

void kmain64(uint32_t magic, uint32_t mbi)
{
    uint64_t start;

    serial_init();
    print("[x86_64] hello from long mode\r\n");
    if (magic != 0x2BADB002u) {
        print("[x86_64] not loaded by a multiboot loader\r\n");
        return;
    }
    print("[x86_64] stage 2 OK\r\n");

    interrupts_init();
    __asm__ volatile("int3");           /* must come back */

    start = timer_ticks();
    while (timer_ticks() - start < 50)
        __asm__ volatile("hlt");
    print("[x86_64] timer: 50 ticks\r\n");
    print("[x86_64] stage 3a OK\r\n");

    pmm_init(mbi);
    paging_init();
    print("[x86_64] free pages "); print_hex(pmm_free_count()); print("\r\n");
    if (!memory_test())
        return;
    print("[x86_64] stage 3b OK\r\n");

    crash(crash_request((const uint32_t *)(uintptr_t)mbi));
}
