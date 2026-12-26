#include "../include/sysstat.h"
#include "../include/fatfs.h"
#include "../include/multiboot.h"
#include "../include/vmm.h"

static sysstat_t g_stat = { -1, -1, -1, 0, { 0 } };
static uint64_t g_idle_cycles, g_last_sample;

static uint64_t rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

void sysstat_idle(void)
{
    uint64_t start = rdtsc();
    __asm__ volatile("sti; hlt");
    g_idle_cycles += rdtsc() - start;
}

/* CPU: the share of the last interval not spent halted */
static void sample_cpu(void)
{
    uint64_t now = rdtsc();
    uint32_t total = (uint32_t)((now - g_last_sample) >> 16);
    uint32_t idle = (uint32_t)(g_idle_cycles >> 16), i;

    if (g_last_sample && total >= 100u) {
        if (idle > total)
            idle = total;
        g_stat.cpu = (int)((total - idle) / (total / 100u));
        if (g_stat.cpu > 100)
            g_stat.cpu = 100;
        for (i = 0u; i + 1u < SYSSTAT_HISTORY; ++i)
            g_stat.history[i] = g_stat.history[i + 1u];
        g_stat.history[SYSSTAT_HISTORY - 1u] = (uint8_t)g_stat.cpu;
    }
    g_last_sample = now;
    g_idle_cycles = 0;
}

/* RAM: physical pages the page allocator can no longer hand out */
static void sample_ram(void)
{
    uint32_t total = vmm_get_total_pages(), free_pages = vmm_get_free_pages();
    if (total && free_pages <= total)
        g_stat.ram = (int)((total - free_pages) / (total / 100u + 1u));
}

/* Disk: count used clusters, a few FAT sectors per call so that a large disk
 * never stalls the desktop. */
static void sample_disk(void)
{
    static uint32_t next = 2u, used;
    static int wait;
    uint32_t total;

    if (!fatfs_ready()) {
        g_stat.disk = -1;
        return;
    }
    g_stat.disk_in_ram = fatfs_on_ram();
    if (wait > 0) {
        --wait;
        return;
    }
    total = fatfs_scan_used(&next, 8192u, &used);
    if (next == 0u) {                       /* a full pass is done */
        if (total)
            g_stat.disk = (int)(used / (total / 100u + 1u));
        next = 2u;
        used = 0u;
        wait = 30;                          /* look again in 30 seconds */
    }
}

void sysstat_sample(void)
{
    sample_cpu();
    sample_ram();
    sample_disk();
}

const sysstat_t *sysstat_get(void)
{
    return &g_stat;
}
