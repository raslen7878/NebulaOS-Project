/* Entry point. The loader leaves on the stack: argc, argv[], NULL, envp[], NULL */
    .section .text.start, "ax"
    .globl _start
_start:
    xorl  %ebp, %ebp
    movl  (%esp), %eax              /* argc */
    leal  4(%esp), %ebx             /* argv */
    leal  8(%esp,%eax,4), %ecx      /* envp */
    andl  $-16, %esp
    subl  $4, %esp
    pushl %ecx
    pushl %ebx
    pushl %eax
    movl  %ecx, environ
    call  main
    movl  %eax, (%esp)
    call  exit
    .section .note.GNU-stack, "", @progbits
