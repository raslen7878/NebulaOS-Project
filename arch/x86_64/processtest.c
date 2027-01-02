/*
 *  Runs user/utest.c, built into the kernel until there is a disk driver.
 */
#include "process.h"
#include "mem.h"
#include "sched.h"

#define CHECK(x) do { if (!(x)) { print("[x86_64] process test FAILED: " #x "\r\n"); return 0; } } while (0)

extern const uint8_t user_image[], user_image_end[];

static int run(uint64_t mode)
{
    int id = process_create(user_image, (size_t)(user_image_end - user_image), mode);

    return id < 0 ? -1 : thread_join(id);
}

int process_test(void)
{
    size_t size = (size_t)(user_image_end - user_image);
    int a, b, i, round;
    uint64_t pages = 0;

    CHECK(run(0) == 42);

    /* two at once use the same addresses and must not see each other */
    CHECK((a = process_create(user_image, size, 100)) >= 0);
    CHECK((b = process_create(user_image, size, 101)) >= 0);
    CHECK(thread_join(a) == 100);
    CHECK(thread_join(b) == 101);

    for (round = 0; round < 2; round++) {
        CHECK(run(1) == 128 + 14);      /* writes kernel memory */
        CHECK(run(2) == 128 + 13);      /* cli */
        CHECK(run(3) == 7);             /* bad pointers to the kernel */
        CHECK(run(4) == 128 + 14);      /* NULL */
        CHECK(run(5) == 128 + 14);      /* writes its own code */
        CHECK(run(6) == 128 + 14);      /* stack overflow */
        CHECK(run(7) == 128 + 13);      /* int 48 is the kernel's */
        if (round == 0)
            pages = pmm_free_count();
    }
    CHECK(pmm_free_count() == pages);   /* killed processes leak nothing */

    /* fork, wait and brk */
    for (round = 0; round < 2; round++) {
        CHECK(run(8) == 55);
        CHECK(run(9) == 8);
        CHECK(run(10) == 128 + 14);
        thread_sleep(5);                /* let the orphans finish */
        thread_reap();
        if (round == 0)
            pages = pmm_free_count();
    }
    CHECK(pmm_free_count() == pages);

    /* cut images are refused, or still complete enough to run properly */
    pages = pmm_free_count();
    for (i = 0; i < (int)size; i += 97)
        if ((a = process_create(user_image, (size_t)i, 3)) >= 0)
            CHECK(thread_join(a) == 7);
    CHECK(pmm_free_count() == pages);
    CHECK(process_create(user_image, 40, 0) == -1);
    CHECK(process_create("not an ELF file, just text.....................................", 64, 0) == -1);
    return 1;
}
