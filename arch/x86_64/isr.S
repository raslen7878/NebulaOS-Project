/*
 *  Entry stubs for vectors 0-47 (CPU and PIC) and 48 (yield),
 *  plus 128 (system call). Each pushes an error code (0 if the CPU does
 *  not) and its vector, so trap_handler() always sees the same frame.
 */
    .code64
    .text

    .macro STUB n
    .align 16
stub\n:
    .if !(\n == 8 || (\n >= 10 && \n <= 14) || \n == 17 || \n == 21 || \n == 29 || \n == 30)
    pushq $0
    .endif
    pushq $\n
    jmp   common
    .endm

    .altmacro
    .set i, 0
    .rept 49
    STUB %i
    .set i, i + 1
    .endr

    .globl syscall_stub
syscall_stub:
    pushq $0
    pushq $128
    jmp   common

common:
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    cld
    movq  %rsp, %rdi                    /* struct frame *; stack is 16-aligned */
    call  trap_handler
    movq  %rax, %rsp                    /* maybe another thread's frame */
    popq  %r15
    popq  %r14
    popq  %r13
    popq  %r12
    popq  %r11
    popq  %r10
    popq  %r9
    popq  %r8
    popq  %rbp
    popq  %rdi
    popq  %rsi
    popq  %rdx
    popq  %rcx
    popq  %rbx
    popq  %rax
    addq  $16, %rsp                     /* vector and error code */
    iretq

    .section .rodata
    .align 8
    .globl isr_table
isr_table:
    .macro ENTRY n
    .quad stub\n
    .endm
    .set i, 0
    .rept 49
    ENTRY %i
    .set i, i + 1
    .endr
    .section .note.GNU-stack, "", @progbits
