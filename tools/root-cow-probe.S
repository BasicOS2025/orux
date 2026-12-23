/* SPDX-License-Identifier: GPL-2.0-only */
/* Direct 1 GiB low mapping forces actual synchronous COW at 2 GiB guest
 * RAM. Verify instruction writes across page boundaries, fixed mmap
 * zeroing, child stack use, and two independent child lifecycles. */
.section .text
.global _start
_start:
    mov $9,%eax
    xor %edi,%edi
    mov $0x40000000,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    movb $0x31,(%r12)
    movb $0x32,0x3fffffff(%r12)
    movb $0x55,0x2000(%r12)
    movq $0x11223344,0xffc(%r12)
    mov $2,%r13d
again:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz parent
    cmpb $0x31,(%r12)
    jne fail
    cmpb $0x32,0x3fffffff(%r12)
    jne fail
    cmpq $0x11223344,0xffc(%r12)
    jne fail
    movb $0x61,(%r12)
    movb $0x62,0x3fffffff(%r12)
    movq $0x66778899,0xffc(%r12)
    mov $9,%eax
    lea 0x2000(%r12),%rdi
    mov $4096,%esi
    mov $3,%edx
    mov $0x32,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    lea 0x2000(%r12),%rdi
    cmp %rdi,%rax
    jne fail
    cmpb $0,0x2000(%r12)
    jne fail
    cmpb $0x61,(%r12)
    jne fail
    cmpb $0x62,0x3fffffff(%r12)
    jne fail
    cmpq $0x66778899,0xffc(%r12)
    jne fail
    xor %edi,%edi
    jmp finish
parent:
    mov %rax,%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
    cmpb $0x31,(%r12)
    jne fail
    cmpb $0x32,0x3fffffff(%r12)
    jne fail
    cmpb $0x55,0x2000(%r12)
    jne fail
    cmpq $0x11223344,0xffc(%r12)
    jne fail
    dec %r13d
    jnz again
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
ok:.ascii "ROOT_COW_OK\n"
ok_end:
bad:.ascii "ROOT_COW_FAIL\n"
bad_end:
.section .bss
.balign 4
result:.skip 4
.section .note.GNU-stack,"",@progbits
