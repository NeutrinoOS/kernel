#if defined(__aarch64__)
.section .text
.global _start
.type _start, %function
_start:
    mov x29, xzr
    bl neutrino_crt_start
    brk #0
.size _start, . - _start
.section .note.GNU-stack,"",%progbits
#else
.section .text
.global _start
.type _start, @function

_start:
    xor %rbp, %rbp
    and $-16, %rsp
    call neutrino_crt_start
    ud2

.size _start, . - _start

.section .note.GNU-stack,"",@progbits

#endif
