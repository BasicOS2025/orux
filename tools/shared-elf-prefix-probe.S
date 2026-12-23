/* SPDX-License-Identifier: GPL-2.0-only */
/* Genuine immutable ELF prefix sharing with independent private state.
 * The large read-only segment is a real PT_LOAD, not virtual reservation. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae holder
    call check_blob
    movb $0x22,private_byte(%rip)
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz root_wait
    call check_blob
    call verify_protected
    cmpb $0x22,private_byte(%rip)
    jne fail
    movb $0x23,private_byte(%rip)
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
root_wait:
    mov %rax,%rdi
    call wait_one
    call verify_protected
    call check_blob
    cmpb $0x22,private_byte(%rip)
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp exit_zero
holder:
    call check_blob
    call verify_protected
    movb $0x31,private_byte(%rip)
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
    call check_blob
    call verify_protected
    cmpb $0x31,private_byte(%rip)
    jne fail
    movb $0x32,private_byte(%rip)
    /* A memfd is physically backed in the child's independent tail. */
    mov $319,%eax
    lea memname(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    js fail
    mov %eax,%r12d
    mov $77,%eax
    mov %r12d,%edi
    mov $4096,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $1,%eax
    mov %r12d,%edi
    lea private_byte(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    mov $8,%eax
    mov %r12d,%edi
    xor %esi,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    jne fail
    xor %eax,%eax
    mov %r12d,%edi
    lea read_byte(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $0x32,read_byte(%rip)
    jne fail
    mov $3,%eax
    mov %r12d,%edi
    syscall
    test %rax,%rax
    jne fail
    jmp exit_zero
parent_wait:
    mov %rax,%rdi
    call wait_one
    call verify_protected
    call check_blob
    cmpb $0x31,private_byte(%rip)
    jne fail
    jmp exit_zero
verify_protected:
    mov $10,%eax
    lea blob(%rip),%rdi
    mov $4096,%esi
    mov $3,%edx
    syscall
    cmp $-13,%rax
    jne fail
    mov $9,%eax
    lea blob(%rip),%rdi
    mov $4096,%esi
    mov $3,%edx
    mov $0x32,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    cmp $-13,%rax
    jne fail
    ret
check_blob:
    lea blob(%rip),%rax
    cmpb $0x5a,(%rax)
    jne fail
    cmpb $0x5a,0x13fffff(%rax)
    jne fail
    ret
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
exit_zero:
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
memname:.asciz "shared-prefix-private-test"
ok:.ascii "SHARED_ELF_PREFIX_OK\n"
ok_end:
bad:.ascii "SHARED_ELF_PREFIX_FAIL\n"
bad_end:
.balign 4096
blob:.fill 0x1400000,1,0x5a
.section .bss
.balign 8
args:.skip 24
result:.skip 4
private_byte:.skip 1
read_byte:.skip 1
.section .note.GNU-stack,"",@progbits
