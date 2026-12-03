/* Minimal freestanding entry point for the libc-compat smoke test. */
    .text
    .globl _start
    .type  _start, %function
_start:
    xor     %rbp, %rbp
    and     $-16, %rsp
    call    test_main
    mov     %eax, %edi
    call    exit
    ud2
    .size _start, .-_start

    .section .note.GNU-stack, "", %progbits
