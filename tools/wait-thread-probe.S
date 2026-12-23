/* SPDX-License-Identifier: GPL-2.0-only */
/* Blocking wait4/waitid may not starve a sibling thread needed to wake child. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jb root
    mov 16(%rsp),%rax
    cmpb $45,(%rax)
    je child
    movb $1,use_waitid(%rip)
root:
    mov $293,%eax
    lea pipefds(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    cmpl $3,pipefds(%rip)
    jne fail
    cmpl $4,pipefds+4(%rip)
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
    jnz parent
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
parent:
    mov %rax,%r12
    mov $56,%eax
    mov $0x10900,%edi
    lea stack_end(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz worker
    movb $1,phase(%rip)
    cmpb $0,use_waitid(%rip)
    jne id_wait
    mov $61,%eax
    mov %r12,%rdi
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    cmp %r12,%rax
    jne fail
    cmpl $0,status(%rip)
    jne fail
    jmp verified
id_wait:
    mov $247,%eax
    mov $1,%edi
    mov %r12,%rsi
    lea info(%rip),%rdx
    mov $4,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    jne fail
    cmpl %r12d,info+16(%rip)
    jne fail
    cmpl $0,info+24(%rip)
    jne fail
verified:
    cmpb $1,wrote(%rip)
    jne fail
    lea ok4(%rip),%rsi
    mov $ok4_end-ok4,%edx
    cmpb $0,use_waitid(%rip)
    je report
    lea okid(%rip),%rsi
    mov $okid_end-okid,%edx
report:
    mov $1,%eax
    mov $1,%edi
    syscall
    xor %edi,%edi
    jmp exit_group
worker:
    cmpb $1,phase(%rip)
    jne worker
    movb $1,wrote(%rip)
    mov $1,%eax
    mov $4,%edi
    lea value(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    xor %edi,%edi
    mov $60,%eax
    syscall
    jmp fail
child:
    mov $0,%eax
    mov $3,%edi
    lea bytebuf(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $120,bytebuf(%rip)
    jne fail
    xor %edi,%edi
    jmp exit_group
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
exit_group:
    mov $231,%eax
    syscall
.section .rodata
self:.asciz "/proc/self/exe"
mode:.asciz "--type=renderer"
value:.byte 120
ok4:.ascii "WAIT4_THREAD_PROGRESS_OK\n"
ok4_end:
okid:.ascii "WAITID_THREAD_PROGRESS_OK\n"
okid_end:
bad:.ascii "WAIT_THREAD_PROGRESS_FAIL\n"
bad_end:
.section .bss
.balign 8
pipefds:.skip 8
status:.skip 4
info:.skip 128
args:.skip 24
phase:.skip 1
wrote:.skip 1
use_waitid:.skip 1
bytebuf:.skip 1
.balign 16
stack:.skip 65536
stack_end:
.section .note.GNU-stack,"",@progbits
