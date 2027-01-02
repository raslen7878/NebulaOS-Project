/* the test program, as data inside the kernel */
    .section .rodata
    .balign 16
    .globl user_image, user_image_end
user_image:
    .incbin "utest.elf"
user_image_end:
    .section .note.GNU-stack, "", @progbits
