/* i386 cdecl setjmp/longjmp for Duktape's error handling. */
.text
.global setjmp
setjmp:
    mov 4(%esp), %eax
    mov %ebx, 0(%eax)
    mov %esi, 4(%eax)
    mov %edi, 8(%eax)
    mov %ebp, 12(%eax)
    lea 4(%esp), %ecx
    mov %ecx, 16(%eax)
    mov (%esp), %ecx
    mov %ecx, 20(%eax)
    xor %eax, %eax
    ret
.global longjmp
longjmp:
    mov 4(%esp), %edx
    mov 8(%esp), %eax
    test %eax, %eax
    jnz 1f
    inc %eax
1:  mov 0(%edx), %ebx
    mov 4(%edx), %esi
    mov 8(%edx), %edi
    mov 12(%edx), %ebp
    mov 16(%edx), %esp
    jmp *20(%edx)
/* void js_on_stack(void (*fn)(void *), void *arg, void *stack_top) */
.global js_on_stack
js_on_stack:
    push %ebp
    mov %esp, %ebp
    mov 16(%ebp), %esp
    and $-16, %esp
    sub $12, %esp
    pushl 12(%ebp)
    call *8(%ebp)
    mov %ebp, %esp
    pop %ebp
    ret
.section .note.GNU-stack,"",@progbits
