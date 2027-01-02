/* the kernel passes one argument in rdi */
    .section .text.start, "ax"
    .globl _start
_start:
    xorl  %ebp, %ebp
    andq  $-16, %rsp
    call  umain
    movq  %rax, %rdi
    movl  $1, %eax                  /* exit */
    int   $0x80
1:  jmp   1b
    .section .note.GNU-stack, "", @progbits
