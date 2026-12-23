/* SPDX-License-Identifier: GPL-2.0-only */
/* A nested child survives its parent's real exit. It completes its
 * work, then the virtual reaper must release the orphan slot safely. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae parent_mode
    mov $53,%eax
    mov $1,%edi
    mov $0x801,%esi
    xor %edx,%edx
    lea pair(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    mov $3,%r13d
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
    jnz wait_parent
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
wait_parent:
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
    mov $100,%r12d
read_orphan:
    xor %eax,%eax
    mov $4,%edi
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    je received
    cmp $-11,%rax
    jne fail
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    dec %r12d
    jnz read_orphan
    jmp fail
received:
    cmpb $0x71,token(%rip)
    jne fail
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    dec %r13d
    jnz again
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
parent_mode:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz success
    mov $35,%eax
    lea orphan_delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $1,%eax
    mov $3,%edi
    lea message(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
success:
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
self:.asciz "/proc/self/exe"
mode:.asciz "--type=renderer"
message:.byte 0x71
.balign 8
delay:.quad 0,20000000
orphan_delay:.quad 0,100000000
ok:.ascii "ORPHAN_REAP_OK\n"
ok_end:
bad:.ascii "ORPHAN_REAP_FAIL\n"
bad_end:
.section .bss
.balign 8
pair:.skip 8
args:.skip 24
result:.skip 4
token:.skip 1
.section .note.GNU-stack,"",@progbits
