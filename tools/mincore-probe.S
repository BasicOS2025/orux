/* SPDX-License-Identifier: GPL-2.0-only */
/* Real committed pages and reserved-but-unbacked pages must differ. */
.section .text
.global _start
_start:
    mov $27,%eax
    lea resident(%rip),%rdi
    and $-4096,%rdi
    mov $4096,%esi
    lea vec(%rip),%rdx
    syscall
    test %rax,%rax
    jne fail
    cmpb $1,vec(%rip)
    jne fail
    mov $9,%eax
    movabs $0x200000000,%rdi
    mov $8192,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $27,%eax
    mov %r12,%rdi
    mov $8192,%esi
    lea vec(%rip),%rdx
    syscall
    test %rax,%rax
    jne fail
    cmpw $0,vec(%rip)
    jne fail
    mov $10,%eax
    mov %r12,%rdi
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x5a,(%r12)
    mov $27,%eax
    mov %r12,%rdi
    mov $8192,%esi
    lea vec(%rip),%rdx
    syscall
    test %rax,%rax
    jne fail
    cmpw $1,vec(%rip)
    jne fail
    mov $11,%eax
    mov %r12,%rdi
    mov $8192,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $27,%eax
    mov %r12,%rdi
    mov $8192,%esi
    lea vec(%rip),%rdx
    syscall
    cmp $-12,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .data
.balign 4096
resident: .byte 0
vec: .byte 0,0
.section .rodata
ok: .ascii "MINCORE_REAL_BACKING_OK\n"
ok_end:
