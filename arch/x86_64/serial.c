#include "k64.h"

#define COM1 0x3F8

void serial_init(void)
{
    outb(COM1 + 1, 0);
    outb(COM1 + 3, 0x80);               /* divisor access: 38400 baud */
    outb(COM1 + 0, 3);
    outb(COM1 + 1, 0);
    outb(COM1 + 3, 0x03);               /* 8N1 */
    outb(COM1 + 2, 0xC7);
}

void print(const char *s)
{
    for (; *s; s++) {
        while (!(inb(COM1 + 5) & 0x20))
            ;
        outb(COM1, (uint8_t)*s);
    }
}

void print_hex(uint64_t v)
{
    char s[19] = "0x";
    int i;
    for (i = 0; i < 16; i++)
        s[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 15u];
    s[18] = '\0';
    print(s);
}

void print_field(const char *name, uint64_t v)
{
    print("  ");
    print(name);
    print(" ");
    print_hex(v);
}
