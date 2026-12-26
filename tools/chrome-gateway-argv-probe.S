/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only argv recorder; never a replacement for actual Chrome. */
.section .text
.global _start
_start:
    mov (%rsp),%r12
    lea 8(%rsp),%r13
    xor %r14d,%r14d
next:
    cmp %r12,%r14
    jae none
    mov (%r13,%r14,8),%rsi
    lea expected(%rip),%rdi
    mov $expected_end-expected,%ecx
compare:
    movb (%rsi),%al
    cmpb (%rdi),%al
    jne different
    inc %rsi
    inc %rdi
    dec %ecx
    jne compare
    jmp found
different:
    inc %r14
    jmp next
found:
    lea good(%rip),%rsi
    mov $good_end-good,%edx
    jmp output
none:
    lea absent(%rip),%rsi
    mov $absent_end-absent,%edx
output:
    mov $1,%eax
    mov $1,%edi
    syscall
    xor %edi,%edi
    mov $231,%eax
    syscall
.section .rodata
expected:.asciz "--proxy-server=http://10.0.2.2:38163"
expected_end:
good:.ascii "CHROME_GATEWAY_FLAG_OK\n"
good_end:
absent:.ascii "CHROME_GATEWAY_ABSENT_OK\n"
absent_end:
.section .note.GNU-stack,"",@progbits
