/* SPDX-License-Identifier: GPL-2.0-only */
/* Pass the number of 512MiB high renderer reservations (0..4) so
 * exactly ~1536MiB high remains. Force a >1536MiB private fork copy split
 * between genuine low and high regions; verify both sides retain data. */
.section .text
.global _start
_start:
    xor %r13d,%r13d
    cmpq $2,(%rsp)
    jb start_hold
    mov 16(%rsp),%rax
    movzbl (%rax),%r13d
    cmp $48,%r13d
    jb renderer
    cmp $52,%r13d
    ja renderer
    sub $48,%r13d
start_hold:
    xor %r14d,%r14d
hold:
    cmp %r13d,%r14d
    jae allocate
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz record
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
    mov $59,%eax
    xor %edx,%edx
    syscall
    jmp fail
record:
    lea pids(%rip),%rdx
    mov %rax,(%rdx,%r14,8)
    inc %r14d
    jmp hold
allocate:
    mov $9,%eax
    xor %edi,%edi
    mov $0x5f000000,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov %rax,%rdi
    mov $10,%eax
    mov $0x5f000000,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x17,(%r12)
    movb $0x19,0x5effffff(%r12)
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
    cmpb $0x17,(%r12)
    jne fail
    cmpb $0x19,0x5effffff(%r12)
    jne fail
    movb $0x23,(%r12)
    movb $0x25,0x5effffff(%r12)
    jmp success
parent:
    mov %rax,%rdi
    call wait_one
    cmpb $0x17,(%r12)
    jne fail
    cmpb $0x19,0x5effffff(%r12)
    jne fail
    xor %r14d,%r14d
release:
    cmp %r13d,%r14d
    jae done
    lea pids(%rip),%rax
    mov (%rax,%r14,8),%rdi
    call wait_one
    inc %r14d
    jmp release
done:
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
renderer:
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
success:
    xor %edi,%edi
    mov $60,%eax
    syscall
wait_one:
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
    ret
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
    mov $60,%eax
    syscall
.section .rodata
self:.asciz "/proc/self/exe"
mode:.asciz "--type=renderer"
.balign 8
delay:.quad 0,200000000
ok:.ascii "SPLIT_FORK_OK\n"
ok_end:
bad:.ascii "SPLIT_FORK_FAIL\n"
bad_end:
.section .bss
.balign 8
args:.skip 24
pids:.skip 32
result:.skip 4
.section .note.GNU-stack,"",@progbits
