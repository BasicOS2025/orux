/* SPDX-License-Identifier: GPL-2.0-only */
/* Model Qt startDetached: scheduled manager, legacy vfork fallback,
 * setsid, shared vfork with PIDFD, real exec and inherited completion pipe. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jb root
    mov 16(%rsp),%rax
    cmpb $'m',(%rax)
    je manager
    cmpb $'d',(%rax)
    jne fail
    mov $1,%eax
    mov $4,%edi
    lea marker(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    jmp success
root:
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz root_child
    mov %rax,%rdi
    call waitchild
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
root_child:
    lea manager_argv(%rip),%rsi
    jmp execute
manager:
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
    mov $58,%eax
    syscall
    test %rax,%rax
    js fail
    jz intermediate
    mov %rax,%r12
    mov $3,%eax
    mov $4,%edi
    syscall
    mov %r12,%rdi
    call waitchild
    mov $7,%eax
    lea pollfd(%rip),%rdi
    mov $1,%esi
    mov $5000,%edx
    syscall
    cmp $1,%rax
    jne fail
    mov $0,%eax
    mov $3,%edi
    lea readbuf(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $'X',readbuf(%rip)
    jne fail
    jmp success
intermediate:
    mov $112,%eax
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $124,%eax
    xor %edi,%edi
    syscall
    cmp %r12,%rax
    jne fail
    mov $56,%eax
    mov $0x5111,%edi
    lea grand_stack_end(%rip),%rsi
    lea pidfd(%rip),%rdx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz success
    lea detached_argv(%rip),%rsi
execute:
    lea self(%rip),%rdi
    lea envp(%rip),%rdx
    mov $59,%eax
    syscall
    jmp fail
waitchild:
    mov $61,%eax
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    cmpl $0,status(%rip)
    jne fail
    ret
success:
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
self: .asciz "/proc/self/exe"
manager_name: .asciz "manager"
detached_name: .asciz "detached"
marker: .ascii "X"
ok: .ascii "LEGACY_VFORK_DETACH_OK\n"
ok_end:
.section .data
.balign 8
manager_argv: .quad self,manager_name,0
detached_argv: .quad self,detached_name,0
envp: .quad 0
pollfd: .long 3
.short 1,0
.section .bss
status: .skip 4
pidfd: .skip 4
pipefds: .skip 8
readbuf: .skip 1
.balign 16
grand_stack: .skip 65536
grand_stack_end:
