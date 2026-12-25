/* SPDX-License-Identifier: GPL-2.0-only */
/* Real FS-relative byte/dword/qword TEST operands and arithmetic flags. */
.global _start
.section .text
_start:
    lea tls(%rip), %rsi
    mov $0x1002, %edi
    mov $158, %eax
    syscall
    test %eax, %eax
    jne fail
    xor %eax, %eax
    mov $0x80000000, %ecx
    add %ecx, %ecx
    testb $1, %fs:(%rax)
    jz fail
    js fail
    jp fail
    jc fail
    jo fail
    testb $0x80, %fs:1(%rax)
    jz fail
    jns fail
    jp fail
    testb $3, %fs:2(%rax)
    jz fail
    jnp fail
    testb $4, %fs:2(%rax)
    jnz fail
    js fail
    jnp fail
    testl $0x80000000, %fs:4(%rax)
    jz fail
    jns fail
    jnp fail
    testq $-2147483648, %fs:8(%rax)
    jz fail
    jns fail
    jnp fail
    lea good(%rip), %rsi
    mov $1, %edi
    mov $1, %eax
    mov $good_end-good, %edx
    syscall
    xor %edi, %edi
    jmp exit
fail:
    mov $1, %edi
exit:
    mov $60, %eax
    syscall
.section .rodata
.align 8
tls:
    .byte 1,128,3,0
    .long 0x80000000
    .quad 0x8000000000000000
good:
    .ascii "FS_TEST_IMMEDIATE_OK\n"
good_end:
.section .note.GNU-stack,"",@progbits
