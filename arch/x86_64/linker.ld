ENTRY(_start)
SECTIONS
{
    . = 1M;
    kernel_start = .;
    .text   : { KEEP(*(.multiboot)) *(.text*) }
    .rodata : ALIGN(4K) { *(.rodata*) }
    .data   : ALIGN(4K) { *(.data*) }
    .bss    : ALIGN(4K) { *(.bss*) *(COMMON) }
    kernel_end = .;
    /DISCARD/ : { *(.eh_frame) *(.note*) *(.comment) }
}
