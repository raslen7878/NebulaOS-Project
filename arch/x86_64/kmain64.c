/*
 *  Stage 2 of the 64-bit port: prove long mode works and report on serial.
 *  Nothing is shared with the 32-bit kernel except include/types.h.
 */
#include "types.h"

_Static_assert(sizeof(void *) == 8 && sizeof(uintptr_t) == 8, "64-bit build");
_Static_assert(sizeof(size_t) == 8 && sizeof(uint64_t) == 8, "type sizes");

static void outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port));
}

static uint8_t inb(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

#define COM1 0x3F8

static void serial_init(void)
{
    outb(COM1 + 1, 0);
    outb(COM1 + 3, 0x80);               /* divisor access: 38400 baud */
    outb(COM1 + 0, 3);
    outb(COM1 + 1, 0);
    outb(COM1 + 3, 0x03);               /* 8N1 */
    outb(COM1 + 2, 0xC7);
}

static void print(const char *s)
{
    for (; *s; s++) {
        while (!(inb(COM1 + 5) & 0x20))
            ;
        outb(COM1, (uint8_t)*s);
    }
}

static void print_hex(uint64_t v)
{
    char s[19] = "0x";
    int i;
    for (i = 0; i < 16; i++)
        s[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15u];
    s[18] = '\0';
    print(s);
}

void kmain64(uint32_t magic, uint32_t mbi)
{
    uint64_t efer_lo, efer_hi, cs;
    static volatile uint64_t probe;
    volatile uint64_t *alias = (volatile uint64_t *)(uintptr_t)&probe;

    serial_init();
    print("[x86_64] hello from long mode\r\n");

    __asm__ volatile("rdmsr" : "=a"(efer_lo), "=d"(efer_hi) : "c"(0xC0000080));
    __asm__ volatile("mov %%cs, %0" : "=r"(cs));
    (void)efer_hi;
    *alias = 0x1122334455667788ull;     /* a full 64-bit store and load */

    print("[x86_64] kmain64 at ");  print_hex((uintptr_t)kmain64);
    print("\r\n[x86_64] cs ");      print_hex(cs);
    print("  efer ");               print_hex(efer_lo);
    print("\r\n[x86_64] multiboot magic "); print_hex(magic);
    print("  info ");               print_hex(mbi);
    print("\r\n[x86_64] ");
    print((efer_lo & 0x400u) && cs == 0x08u && probe == 0x1122334455667788ull &&
          magic == 0x2BADB002u ? "stage 2 OK" : "stage 2 FAIL");
    print("\r\n");
}
