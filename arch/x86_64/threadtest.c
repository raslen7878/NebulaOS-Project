/*
 *  Checks of the scheduler, run at every boot while the port is young.
 */
#include "k64.h"
#include "mem.h"
#include "sched.h"

#define CHECK(x) do { if (!(x)) { print("[x86_64] thread test FAILED: " #x "\r\n"); return 0; } } while (0)
#define N 4

static volatile uint64_t spins[N], bad, slept;
static volatile int stop;

/* never yields: only the timer can take the CPU away */
static void spinner(void *arg)
{
    uint64_t k = (uintptr_t)arg, i, a, b;

    while (!stop) {
        a = b = 0;
        for (i = 0; i < 1000; i++) {
            a += i * (k + 1);
            __asm__ volatile("" : "+r"(a));     /* keep the loop */
            b += k + 1;
        }
        if (a != 499500 * (k + 1) || b != 1000 * (k + 1))
            bad++;                              /* registers got mixed up */
        spins[k]++;
    }
}

static void allocator(void *arg)
{
    uint64_t k = (uintptr_t)arg, i, j;

    for (i = 0; i < 2000; i++) {
        size_t n = 16 + (i * 37 + k * 101) % 3000;
        unsigned char *p = kmalloc(n);

        if (!p) {
            bad++;
            return;
        }
        for (j = 0; j < n; j++)
            p[j] = (unsigned char)(k + i);
        if (i % 7 == 0)
            thread_yield();
        for (j = 0; j < n; j++)
            if (p[j] != (unsigned char)(k + i))
                bad++;
        kfree(p);
    }
}

static void sleeper(void *arg)
{
    uint64_t start = timer_ticks();

    (void)arg;
    thread_sleep(20);
    slept = timer_ticks() - start;
}

static void nothing(void *arg)
{
    (void)arg;
}

int thread_test(void)
{
    int id[MAX_THREADS], i, n, round;
    uint64_t pages;

    for (i = 0; i < N; i++)
        CHECK((id[i] = thread_create(spinner, (void *)(uintptr_t)i)) >= 0);
    thread_sleep(30);
    stop = 1;
    for (i = 0; i < N; i++)
        thread_join(id[i]);
    for (i = 0; i < N; i++)
        CHECK(spins[i] > 0);

    for (i = 0; i < N; i++)
        CHECK((id[i] = thread_create(allocator, (void *)(uintptr_t)i)) >= 0);
    for (i = 0; i < N; i++)
        thread_join(id[i]);
    CHECK(bad == 0);
    CHECK(kheap_used() == 0);

    CHECK((id[0] = thread_create(sleeper, NULL)) >= 0);
    thread_join(id[0]);
    CHECK(slept >= 20 && slept < 40);

    /* fill every slot, twice: nothing may leak */
    for (round = 0, pages = 0; round < 2; round++) {
        for (n = 0; n < MAX_THREADS && (id[n] = thread_create(nothing, NULL)) >= 0; n++)
            ;
        CHECK(n == MAX_THREADS - 2);            /* boot and idle hold two */
        for (i = 0; i < n; i++)
            thread_join(id[i]);
        if (round == 0)
            pages = pmm_free_count();           /* page tables now exist */
    }
    CHECK(pmm_free_count() == pages);
    return 1;
}
