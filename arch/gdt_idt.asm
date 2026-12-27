/*
 *  NebulaOS GDT + IDT + IRQ Assembly Stubs
 *
 *  إدارة المقاطعات وجداول الوصف
 *
 *  Every stub builds the same frame (see include/trapframe.h):
 *      [ss useresp] eflags cs eip | err_code int_no | pusha | ds
 */

.global gdt_flush
.global tss_flush
.global idt_load
.global irq_handler_0
.global irq_handler_1
.global irq_handler_12
.global irq_handler_32
.global isr_syscall
.global user_return_from_frame
.global double_fault_task_entry
.global exception_stub_table
.global irq_stub_table
.global unhandled_stubs

.section .text

/* ============================================================
   GDT Flush
   ============================================================ */
gdt_flush:
    mov 4(%esp), %eax     /* pointer to GDT pointer */
    lgdt (%eax)           /* load GDT */

    /* reload segment registers */
    mov $0x10, %ax        /* data segment selector (index 2 * 8) */
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss

    /* far jump to reload CS */
    ljmp $0x08, $.flush_cs
.flush_cs:
    ret

/* ============================================================
   Load the task register (void tss_flush(uint16_t selector))
   ============================================================ */
tss_flush:
    mov 4(%esp), %ax
    ltr %ax
    ret

/* ============================================================
   IDT Load
   ============================================================ */
idt_load:
    mov 4(%esp), %eax
    lidt (%eax)
    ret

/* ============================================================
   Hardware IRQ stubs: irq_handler_0 .. irq_handler_15 -> vectors 32..47
   ============================================================ */
.macro IRQ_STUB n
.global irq_handler_\n
irq_handler_\n:
    push $0               /* fake error code */
    push $(32 + \n)       /* vector number */
    jmp irq_common_stub
.endm

IRQ_STUB 0
IRQ_STUB 1
IRQ_STUB 2
IRQ_STUB 3
IRQ_STUB 4
IRQ_STUB 5
IRQ_STUB 6
IRQ_STUB 7
IRQ_STUB 8
IRQ_STUB 9
IRQ_STUB 10
IRQ_STUB 11
IRQ_STUB 12
IRQ_STUB 13
IRQ_STUB 14
IRQ_STUB 15

/* Legacy placeholder kept so old references still link. Not in the IDT. */
irq_handler_32:
    push $0
    push $64
    jmp irq_common_stub

/* ============================================================
   System call gate: int 0x80 (DPL 3)
   eax = number, ebx ecx edx esi edi = arguments, result in eax
   ============================================================ */
isr_syscall:
    push $0
    push $0x80
    jmp syscall_common_stub

/* ============================================================
   CPU exception stubs. Exceptions which push an error code are 8, 10-14, 17, 21, 29, 30.
   ============================================================ */
.macro EXCEPTION_NOERR number
.global exception_handler_\number
exception_handler_\number:
    push $0
    push $\number
    jmp exception_common_stub
.endm

.macro EXCEPTION_ERR number
.global exception_handler_\number
exception_handler_\number:
    push $\number
    jmp exception_common_stub
.endm

EXCEPTION_NOERR 0
EXCEPTION_NOERR 1
EXCEPTION_NOERR 2
EXCEPTION_NOERR 3
EXCEPTION_NOERR 4
EXCEPTION_NOERR 5
EXCEPTION_NOERR 6
EXCEPTION_NOERR 7
EXCEPTION_ERR   8        /* never used: #DF goes through a task gate */
EXCEPTION_NOERR 9
EXCEPTION_ERR   10
EXCEPTION_ERR   11
EXCEPTION_ERR   12
EXCEPTION_ERR   13
EXCEPTION_ERR   14
EXCEPTION_NOERR 15
EXCEPTION_NOERR 16
EXCEPTION_ERR   17
EXCEPTION_NOERR 18
EXCEPTION_NOERR 19
EXCEPTION_NOERR 20
EXCEPTION_ERR   21
EXCEPTION_NOERR 22
EXCEPTION_NOERR 23
EXCEPTION_NOERR 24
EXCEPTION_NOERR 25
EXCEPTION_NOERR 26
EXCEPTION_NOERR 27
EXCEPTION_NOERR 28
EXCEPTION_ERR   29
EXCEPTION_ERR   30
EXCEPTION_NOERR 31

/* ============================================================
   Vectors 48..255: 208 fixed-size stubs (12 bytes each), so idt.c can
   compute the address of stub N as unhandled_stubs + (N-48)*12.
     6A 00              push $0
     68 imm32           push $vector
     E9 rel32           jmp unhandled_common_stub
   ============================================================ */
.align 4
unhandled_stubs:
.set vec, 48
.rept 208
    .byte 0x6A, 0x00
    .byte 0x68
    .long vec
    .byte 0xE9
    .long unhandled_common_stub - (. + 4)
    .set vec, vec + 1
.endr

/* ============================================================
   void user_return_from_frame(registers_t *frame)
   Leaves the kernel exactly like the common stubs do: esp = frame, restore
   ds/es/fs/gs, popa, drop int_no/err_code, iret. Used to start a (forked)
   user process with a prepared register set. Never returns.
   ============================================================ */
user_return_from_frame:
    mov 4(%esp), %esp
    pop %eax
    mov %eax, %ds
    mov %eax, %es
    mov %eax, %fs
    mov %eax, %gs
    popa
    add $8, %esp
    iret

/* ============================================================
   Double fault: runs as a separate hardware task on its own stack
   ============================================================ */
double_fault_task_entry:
    cli
    call panic_double_fault
1:  cli
    hlt
    jmp 1b

/* ============================================================
   Tables
   ============================================================ */
.section .rodata
.align 4
exception_stub_table:
    .long exception_handler_0, exception_handler_1, exception_handler_2, exception_handler_3
    .long exception_handler_4, exception_handler_5, exception_handler_6, exception_handler_7
    .long exception_handler_8, exception_handler_9, exception_handler_10, exception_handler_11
    .long exception_handler_12, exception_handler_13, exception_handler_14, exception_handler_15
    .long exception_handler_16, exception_handler_17, exception_handler_18, exception_handler_19
    .long exception_handler_20, exception_handler_21, exception_handler_22, exception_handler_23
    .long exception_handler_24, exception_handler_25, exception_handler_26, exception_handler_27
    .long exception_handler_28, exception_handler_29, exception_handler_30, exception_handler_31

irq_stub_table:
    .long irq_handler_0, irq_handler_1, irq_handler_2, irq_handler_3
    .long irq_handler_4, irq_handler_5, irq_handler_6, irq_handler_7
    .long irq_handler_8, irq_handler_9, irq_handler_10, irq_handler_11
    .long irq_handler_12, irq_handler_13, irq_handler_14, irq_handler_15

.section .text

/* ============================================================
   Common stubs: save everything, switch to kernel segments,
   call  void handler(registers_t *regs), restore, iret.
   ============================================================ */
.macro COMMON_STUB name, handler
\name:
\name:
    pusha
    cld                   /* user mode may have set DF */
    xor %eax, %eax
    mov %ds, %ax
    push %eax             /* saved ds (zero-extended) */

    mov $0x10, %ax        /* kernel data segment */
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs

    push %esp             /* registers_t * */
    call \handler
    add $4, %esp

    pop %eax              /* restore the interrupted segments */
    mov %eax, %ds
    mov %eax, %es
    mov %eax, %fs
    mov %eax, %gs

    popa
    add $8, %esp          /* int_no + err_code */
    iret
.endm

COMMON_STUB exception_common_stub, exception_handler
COMMON_STUB irq_common_stub, irq_handler
COMMON_STUB syscall_common_stub, syscall_dispatch
COMMON_STUB unhandled_common_stub, unhandled_interrupt_handler
