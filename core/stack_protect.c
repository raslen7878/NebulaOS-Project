#include "../include/types.h"
#include "../include/serial.h"

/* low byte 0x00 stops string overflows */
uint32_t __stack_chk_guard = 0x595e9a00u;

__attribute__((noreturn)) void __stack_chk_fail(void)
{
    serial_write("[security] kernel stack overflow detected\n");
    for (;;) __asm__ volatile("cli; hlt");
}
