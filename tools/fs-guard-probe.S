/* SPDX-License-Identifier: GPL-2.0-only */
/* FS base over 4GiB, real canary reads/compare after syscall and cooperative
 * syscall boundaries. The canary must remain intact. */
.section .text
.global _start
_start:
    mov $9,%eax
    movabs $0x140000000,%rdi
    mov $4096,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $10,%eax
    mov %r12,%rdi
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movabs $0x6b7be68d699b9900,%r13
    mov %r13,0x28(%r12)
    mov $158,%eax
    mov $0x1002,%edi
    mov %r12,%rsi
    syscall
    test %rax,%rax
    jne fail
    mov %fs:0x28,%rax
    cmp %r13,%rax
    jne fail
    mov $39,%eax
    syscall
    mov %fs:0x28,%rax
    cmp %r13,%rax
    jne fail
    mov %r13,%rax
    sub %fs:0x28,%rax
    jne fail
    mov %r13,%rax
    xor %fs:0x28,%rax
    jne fail
    mov %r13,%rax
    cmp %fs:0x28,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp exit
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
exit:
    mov $231,%eax
    syscall
.section .rodata
ok:.ascii "FS_GUARD_OK\n"
ok_end:
bad:.ascii "FS_GUARD_FAIL\n"
bad_end:
.section .note.GNU-stack,"",@progbits
