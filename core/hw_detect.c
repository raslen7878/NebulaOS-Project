/*
 *  NebulaOS hardware info: every value comes from CPUID or the bootloader.
 */
#include "../include/types.h"
#include "../include/multiboot.h"

static char g_vendor[13];
static char g_brand[49];
static uint32_t g_ram_mb;
static uint32_t g_width, g_height;
static char g_report[256];

static void cpuid(uint32_t leaf, uint32_t *r)
{
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3])
                             : "a"(leaf), "c"(0));
}

/* Call first thing in kernel_main: the bootloader data may be reused later */
void hw_capture_boot_info(void)
{
    const multiboot_info_t *mb = multiboot_info();
    uint64_t bytes = 0;

    if (!mb)
        return;
    if (mb->flags & MULTIBOOT_INFO_FLAG_MMAP) {
        uintptr_t p = mb->mmap_addr, end = p + mb->mmap_length;
        while (p < end) {
            const uint32_t *e = (const uint32_t *)p;   /* size, base, length, type */
            if (e[5] == 1)                             /* usable RAM */
                bytes += (uint64_t)e[3] | ((uint64_t)e[4] << 32);
            p += e[0] + 4;
        }
        g_ram_mb = (uint32_t)(bytes >> 20);
    } else if (mb->flags & MULTIBOOT_INFO_FLAG_MEM) {
        g_ram_mb = (mb->mem_upper >> 10) + 1;
    }
    if (mb->flags & MULTIBOOT_INFO_FLAG_FRAMEBUFFER) {
        g_width = mb->framebuffer_width;
        g_height = mb->framebuffer_height;
    }
}

int hw_detect_init(void)
{
    uint32_t r[4];
    int i, j;

    cpuid(0, r);
    for (i = 0; i < 4; i++) {
        g_vendor[i]     = (char)(r[1] >> (8 * i));
        g_vendor[i + 4] = (char)(r[3] >> (8 * i));
        g_vendor[i + 8] = (char)(r[2] >> (8 * i));
    }
    cpuid(0x80000000u, r);
    if (r[0] >= 0x80000004u)                   /* brand string */
        for (i = 0; i < 3; i++) {
            cpuid(0x80000002u + i, r);
            for (j = 0; j < 16; j++)
                g_brand[i * 16 + j] = (char)(r[j / 4] >> (8 * (j % 4)));
        }
    return 0;
}

static char *put(char *o, const char *s)
{
    while (*s && o < g_report + sizeof(g_report) - 1)
        *o++ = *s++;
    *o = '\0';
    return o;
}

static char *put_dec(char *o, uint32_t v)
{
    char t[11];
    int i = 10;
    t[i] = '\0';
    do { t[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    return put(o, t + i);
}

const char *hw_report(void)
{
    const char *brand = g_brand;
    char *o = g_report;

    hw_detect_init();
    while (*brand == ' ')
        brand++;
    o = put(o, "CPU: ");    o = put(o, *brand ? brand : g_vendor);
    o = put(o, "\nVendor: "); o = put(o, g_vendor);
    o = put(o, "\nUsable RAM: ");
    if (g_ram_mb) { o = put_dec(o, g_ram_mb); o = put(o, " MB"); }
    else o = put(o, "unknown");
    if (g_width) {
        o = put(o, "\nScreen: "); o = put_dec(o, g_width);
        o = put(o, "x"); o = put_dec(o, g_height);
    }
    put(o, "\n");
    return g_report;
}

int hw_print_info(void)
{
    return 0;
}
