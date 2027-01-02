ENTRY(_start)
PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS
{
    . = 0x0000400000000000;
    .text   : { KEEP(*(.text.start)) *(.text*) } :text
    .rodata : { *(.rodata*) } :text
    .data   : ALIGN(4K) { *(.data*) *(.got*) } :data
    .bss    : { *(.bss*) *(COMMON) } :data
    /DISCARD/ : { *(.eh_frame) *(.note*) *(.comment) }
}
