/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only argv reporter; never install in a production Chrome path. */
.section .text
.global _start
_start:
    mov (%rsp),%r12
    lea 8(%rsp),%r13
    xor %r14d,%r14d
loop:
    cmp %r12,%r14
    jae finish
    mov (%r13,%r14,8),%rsi
    xor %edx,%edx
count:
    cmpb $0,(%rsi,%rdx)
    je write
    inc %rdx
    jmp count
write:
    mov $1,%eax
    mov $1,%edi
    syscall
    mov $1,%eax
    mov $1,%edi
    lea nl(%rip),%rsi
    mov $1,%edx
    syscall
    inc %r14
    jmp loop
finish:
    mov $1,%eax
    mov $1,%edi
    lea marker(%rip),%rsi
    mov $marker_end-marker,%edx
    syscall
    mov $60,%eax
    xor %edi,%edi
    syscall
.section .rodata
nl:.byte 10
marker:.ascii "BASICOS_ARGV_TEST_STUB_OK\n"
marker_end:
.section .note.GNU-stack,"",@progbits
