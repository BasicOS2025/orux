/* SPDX-License-Identifier: GPL-2.0-only */
/* Live high holders fill the arena; root maps 1328MiB, leaving too
 * little for the standard 384MiB reserve but enough for a real nested
 * fork and 96MiB root headroom. Argument 1 at 3GiB, 3 at 4GiB. */
.section .text
.global _start
_start:
    cmpq $3,(%rsp)
    jae childmode
    mov $3,%ebx
    cmpq $2,(%rsp)
    jb set_count
    mov 16(%rsp),%rax
    movzbl (%rax),%ebx
    sub $48,%ebx
    cmp $1,%ebx
    jb fail
    cmp $3,%ebx
    ja fail
set_count:
    mov $53,%eax
    mov $1,%edi
    mov $0x801,%esi
    xor %edx,%edx
    lea pair(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    cmpl $3,pair(%rip)
    jne fail
    cmpl $4,pair+4(%rip)
    jne fail
    xor %r13d,%r13d
    xor %r14d,%r14d
hold:
    cmp %ebx,%r14d
    jae main_parent
    call spawn
    lea holders(%rip),%rdx
    mov %rax,(%rdx,%r14,8)
    inc %r14d
    jmp hold
main_parent:
    mov $1,%r13d
    call spawn
    mov %rax,%r15
    mov $9,%eax
    xor %edi,%edi
    mov $0x53000000,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    movb $0x63,(%r12)
    movb $0x65,0x52ffffff(%r12)
    mov %r15,%rdi
    call wait_child
    cmpb $0x63,(%r12)
    jne fail
    cmpb $0x65,0x52ffffff(%r12)
    jne fail
    mov $1,%eax
    mov $3,%edi
    lea tokens(%rip),%rsi
    mov %ebx,%edx
    syscall
    cmp %ebx,%eax
    jne fail
    xor %r14d,%r14d
wait_holders:
    cmp %ebx,%r14d
    jae root_ok
    lea holders(%rip),%rdx
    mov (%rdx,%r14,8),%rdi
    call wait_child
    inc %r14d
    jmp wait_holders
root_ok:
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
spawn:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz spawnret
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    lea holder(%rip),%rax
    test %r13d,%r13d
    jz setmode
    lea parent(%rip),%rax
setmode:
    mov %rax,16(%rsi)
    movq $0,24(%rsi)
    mov $59,%eax
    xor %edx,%edx
    syscall
    jmp fail
spawnret:
    ret
childmode:
    mov 24(%rsp),%rax
    cmpb $112,(%rax)
    je parent_delay
    /* Remain genuinely live until root releases one byte per holder. */
hold_wait:
    xor %eax,%eax
    mov $4,%edi
    lea receive(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    je success
    cmp $-11,%rax
    jne fail
    mov $35,%eax
    lea hold_delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    jmp hold_wait
parent_delay:
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
large_parent:
    mov $9,%eax
    xor %edi,%edi
    mov $0x1d000000,%esi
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
    mov $0x1d000000,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x43,(%r12)
    movb $0x45,0x1cffffff(%r12)
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz parent_wait
    cmpb $0x43,(%r12)
    jne fail
    cmpb $0x45,0x1cffffff(%r12)
    jne fail
    movb $0x52,(%r12)
    movb $0x54,0x1cffffff(%r12)
    jmp success
parent_wait:
    mov %rax,%rdi
    call wait_child
    cmpb $0x43,(%r12)
    jne fail
    cmpb $0x45,0x1cffffff(%r12)
    jne fail
    jmp success
wait_child:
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
success:
    xor %edi,%edi
    mov $60,%eax
    syscall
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
holder:.asciz "holder"
parent:.asciz "parent"
.balign 8
delay:.quad 1,0
hold_delay:.quad 0,20000000
tokens:.ascii "xyz"
ok:.ascii "TIGHT_RESERVE_OK\n"
ok_end:
bad:.ascii "TIGHT_RESERVE_FAIL\n"
bad_end:
.section .bss
.balign 8
pair:.skip 8
receive:.skip 1
.balign 8
args:.skip 32
holders:.skip 24
result:.skip 4
.section .note.GNU-stack,"",@progbits
