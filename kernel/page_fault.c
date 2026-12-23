/* Fatal page-fault reporting. Demand paging stays disabled until virtual
   regions and per-process page tables are enforced by the memory manager. */

#include "../include/types.h"
#include "../include/vgacon.h"
#include "../include/serial.h"

void page_fault_init(void)
{
    /* The IDT is wired during idt_init; this hook is kept for boot ordering. */
}

void page_fault_handler(uint32_t error_code, uint32_t fault_addr)
{
    serial_write("[page-fault] fatal address=");
    serial_write_hex(fault_addr);
    serial_write(" error=");
    serial_write_hex(error_code);
    serial_write(" eip is reported by the CPU exception frame\n");

    vgacon_print("\nFATAL PAGE FAULT\nAddress: 0x");
    vgacon_print_hex(fault_addr);
    vgacon_print(" Error: 0x");
    vgacon_print_hex(error_code);
    vgacon_print("\nSystem halted.\n");
    for (;;) __asm__ volatile("cli; hlt");
}
