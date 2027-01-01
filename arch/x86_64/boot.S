/*
 *  64-bit entry. A Multiboot 1 loader (GRUB, qemu -kernel) leaves us in 32-bit
 *  protected mode: build page tables, switch to long mode, call kmain64().
 */
    .section .multiboot, "a"
    .align 4
    .long 0x1BADB002                    /* magic */
    .long 0x00000003                    /* page align, memory info */
    .long -(0x1BADB002 + 0x00000003)

    .section .text
    .code32
    .globl _start
_start:
    cli
    cld
    movl  $stack_top, %esp
    movl  %ebx, %ebp                    /* multiboot info, kept for kmain64 */
    movl  %eax, %edi                    /* multiboot magic */

    /* .bss is cleared by the loader, so the tables start empty.
       PML4[0] -> PDPT, PDPT[0..3] -> PD, 2 MB pages: identity map of 0..4 GB */
    movl  $pdpt + 3, pml4
    movl  $pd + 3, %eax
    xorl  %ecx, %ecx
1:  movl  %eax, pdpt(,%ecx,8)
    addl  $0x1000, %eax
    incl  %ecx
    cmpl  $4, %ecx
    jne   1b

    movl  $0x83, %eax                   /* present, writable, 2 MB */
    xorl  %ecx, %ecx
2:  movl  %eax, pd(,%ecx,8)
    addl  $0x200000, %eax
    incl  %ecx
    cmpl  $2048, %ecx
    jne   2b

    /* long mode needs a 64-bit CPU: CPUID 0x80000001, EDX bit 29 */
    movl  $0x80000000, %eax
    cpuid
    cmpl  $0x80000001, %eax
    jb    no_long_mode
    movl  $0x80000001, %eax
    cpuid
    btl   $29, %edx
    jnc   no_long_mode

    movl  %cr4, %eax
    orl   $0x20, %eax                   /* PAE */
    movl  %eax, %cr4
    movl  $pml4, %eax
    movl  %eax, %cr3
    movl  $0xC0000080, %ecx             /* EFER.LME */
    rdmsr
    orl   $0x100, %eax
    wrmsr
    movl  %cr0, %eax
    orl   $0x80000000, %eax             /* paging on */
    movl  %eax, %cr0

    lgdt  gdt_ptr
    ljmp  $0x08, $long_start

no_long_mode:                           /* say so on COM1 and stop */
    movl  $message, %esi
    movw  $0x3F8, %dx
3:  lodsb
    testb %al, %al
    jz    4f
    outb  %al, %dx
    jmp   3b
4:  hlt
    jmp   4b

    .code64
long_start:
    movw  $0x10, %ax
    movw  %ax, %ds
    movw  %ax, %es
    movw  %ax, %ss
    xorl  %eax, %eax
    movw  %ax, %fs
    movw  %ax, %gs
    movq  $stack_top, %rsp
    movl  %edi, %edi                    /* zero the upper halves */
    movl  %ebp, %esi
    xorl  %ebp, %ebp
    call  kmain64
5:  cli
    hlt
    jmp   5b

    .section .rodata
message:
    .asciz "[x86_64] this CPU has no long mode\r\n"
    .align 8
gdt:
    .quad 0
    .quad 0x00AF9A000000FFFF            /* 0x08: 64-bit code */
    .quad 0x00CF92000000FFFF            /* 0x10: data */
gdt_ptr:
    .word gdt_ptr - gdt - 1
    .long gdt

    .section .bss
    .align 4096
pml4:       .skip 4096
pdpt:       .skip 4096
pd:         .skip 4096 * 4
stack_bottom:
    .skip 16384
stack_top:
    .section .note.GNU-stack, "", @progbits
