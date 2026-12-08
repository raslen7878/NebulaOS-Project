/*
 * NebulaOS Boot Entry Point
 * Multiboot 1 compliant - ask GRUB for a 32-bit linear graphics mode.
 */
.section .multiboot, "a"
.align 4

#define MULTIBOOT_MAGIC     0x1BADB002
#define MULTIBOOT_FLAGS     0x00000007   /* modules, memory info, and video mode request */
#define MULTIBOOT_CHECKSUM  -(MULTIBOOT_MAGIC + MULTIBOOT_FLAGS)

.long MULTIBOOT_MAGIC
.long MULTIBOOT_FLAGS
.long MULTIBOOT_CHECKSUM
.long 0             /* reserved address fields (flag bit 16 is clear) */
.long 0
.long 0
.long 0
.long 0
.long 0             /* mode_type: linear graphics */
.long 1024           /* preferred width */
.long 768            /* preferred height */
.long 32             /* preferred color depth */

.section .data
.align 4
.global multiboot_magic_value
.global multiboot_info_ptr
multiboot_magic_value:
    .long 0
multiboot_info_ptr:
    .long 0

.section .text, "ax"
.global _start
.type _start, @function
_start:
    /* Disable interrupts */
    cli

    /* Save Multiboot values before BSS clear and C entry. */
    movl %eax, multiboot_magic_value
    movl %ebx, multiboot_info_ptr

    /* Set up stack */
    mov $stack_top, %esp

    /* Clear BSS */
    mov $__bss_start, %edi
    mov $__bss_end, %ecx
    sub $__bss_start, %ecx
    xor %eax, %eax
    cld
    rep stosb

    /* Call kernel main */
    call kernel_main

    /* Halt if kernel returns */
.halt:
    cli
.halt_loop:
    hlt
    jmp .halt_loop

.section .bss, "aw", @nobits
.align 16
stack:
    .skip 16384
stack_top:
