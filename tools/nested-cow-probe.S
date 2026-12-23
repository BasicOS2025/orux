/* SPDX-License-Identifier: GPL-2.0-only */
/* Large real low mapping forces pressure fork. Both sides write different
   pages while the other runs; inherited bytes must remain independent. */
.section .text
.global _start
_start:
    mov $9,%eax
    xor %edi,%edi
    mov $377487360,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    movb $0x11,(%r12)
    movb $0x22,4096(%r12)
    mov $293,%eax
    lea p1(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $293,%eax
    lea p2(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz child
    mov %rax,%r13
    movb $0x33,(%r12)
    mov $1,%eax
    mov p1+4(%rip),%edi
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    xor %eax,%eax
    mov p2(%rip),%edi
    lea received(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $0x33,(%r12)
    jne fail
    cmpb $0x22,4096(%r12)
    jne fail
    mov $61,%eax
    mov %r13,%rdi
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    cmp %r13,%rax
    jne fail
    cmpl $0,status(%rip)
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp exit
child:
    xor %eax,%eax
    mov p1(%rip),%edi
    lea received(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $0x11,(%r12)
    jne fail
    cmpb $0x22,4096(%r12)
    jne fail
    movb $0x44,4096(%r12)
    movb $0x55,(%r12)
    mov $1,%eax
    mov p2+4(%rip),%edi
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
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
ok:.ascii "NESTED_COW_ISOLATION_OK\n"
ok_end:
bad:.ascii "NESTED_COW_ISOLATION_FAIL\n"
bad_end:
token:.byte 1
.section .bss
.align 8
p1:.space 8
p2:.space 8
status:.space 4
received:.space 1
