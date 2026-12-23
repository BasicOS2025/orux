/* SPDX-License-Identifier: GPL-2.0-only */
/* Run with 4GiB guest RAM. Three exited, unreaped 512MiB children
 * retain their wait records; the fourth (large parent) needs a nested
 * fork while fresh high and root low headroom are exhausted. */
.section .text
.global _start
_start:
    cmpq $3,(%rsp)
    jae childmode
    xor %r13d,%r13d
    xor %r14d,%r14d
hold:
    cmp $3,%r14d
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
    mov $0x60000000,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    movb $0x63,(%r12)
    movb $0x65,0x5fffffff(%r12)
    mov %r15,%rdi
    call wait_child
    cmpb $0x63,(%r12)
    jne fail
    cmpb $0x65,0x5fffffff(%r12)
    jne fail
    xor %r14d,%r14d
wait_holders:
    cmp $3,%r14d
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
    jne success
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
ok:.ascii "ZOMBIE_RAM_OK\n"
ok_end:
bad:.ascii "ZOMBIE_RAM_FAIL\n"
bad_end:
.section .bss
.balign 8
args:.skip 32
holders:.skip 24
result:.skip 4
.section .note.GNU-stack,"",@progbits
