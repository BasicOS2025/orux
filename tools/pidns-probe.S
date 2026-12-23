/* SPDX-License-Identifier: GPL-2.0-only */
/* Two real nested PID namespaces, PID 1 and parent-invisible init, with
   ancestor-visible SCM_CREDENTIALS and parent-owned wait. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae renderer
    mov $56,%eax
    mov $0x30000011,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz outer_wait
    lea self(%rip),%rdi
    lea arguments(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
    xor %edx,%edx
    mov $59,%eax
    syscall
    jmp fail
outer_wait:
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
    mov $1,%eax
    mov $1,%edi
    lea done(%rip),%rsi
    mov $done_end-done,%edx
    syscall
    jmp success
renderer:
    mov $39,%eax
    syscall
    cmp $1,%eax
    jne fail
    mov $110,%eax
    syscall
    test %eax,%eax
    jne fail
    /* Map exactly the real parent identity in the outer user namespace. */
    mov $2,%eax
    lea uid_map(%rip),%rdi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,%edi
    mov $1,%eax
    lea map_data(%rip),%rsi
    mov $map_end-map_data,%edx
    syscall
    cmp $map_end-map_data,%rax
    jne fail
    mov $2,%eax
    lea setgroups(%rip),%rdi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,%edi
    mov $1,%eax
    lea deny(%rip),%rsi
    mov $5,%edx
    syscall
    cmp $5,%rax
    jne fail
    mov $2,%eax
    lea gid_map(%rip),%rdi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,%edi
    mov $1,%eax
    lea map_data(%rip),%rsi
    mov $map_end-map_data,%edx
    syscall
    cmp $map_end-map_data,%rax
    jne fail
    mov $53,%eax
    mov $1,%edi
    mov $5,%esi
    xor %edx,%edx
    lea pair(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    mov $54,%eax
    mov pair(%rip),%edi
    mov $1,%esi
    mov $16,%edx
    lea one(%rip),%r10
    mov $4,%r8d
    syscall
    test %rax,%rax
    jne fail
    mov $56,%eax
    mov $0x30000011,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz inner_wait
    mov $39,%eax
    syscall
    cmp $1,%eax
    jne fail
    mov $110,%eax
    syscall
    test %eax,%eax
    jne fail
    mov $1,%eax
    mov pair+4(%rip),%edi
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    jmp success
inner_wait:
    mov %rax,%r13
    cmp $1,%r13
    jle fail
    lea receive(%rip),%rax
    mov %rax,iov(%rip)
    movq $1,iov+8(%rip)
    lea iov(%rip),%rax
    mov %rax,msg+16(%rip)
    movq $1,msg+24(%rip)
    lea control(%rip),%rax
    mov %rax,msg+32(%rip)
    movq $32,msg+40(%rip)
    mov $47,%eax
    mov pair(%rip),%edi
    lea msg(%rip),%rsi
    xor %edx,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $0x77,receive(%rip)
    jne fail
    cmpq $28,control(%rip)
    jne fail
    cmpl %r13d,control+16(%rip)
    jne fail
    mov %r13,%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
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
uid_map:.asciz "/proc/self/uid_map"
gid_map:.asciz "/proc/self/gid_map"
setgroups:.asciz "/proc/self/setgroups"
map_data:.ascii "0 1000 1\n"
map_end:
deny:.ascii "deny\n"
self:.asciz "/proc/self/exe"
mode:.asciz "--type=renderer"
one:.long 1
token:.byte 0x77
done:.ascii "NESTED_PIDNS_OK\n"
done_end:
bad:.ascii "NESTED_PIDNS_FAIL\n"
bad_end:
.section .bss
.balign 8
arguments:.skip 24
result:.skip 4
pair:.skip 8
receive:.skip 8
iov:.skip 16
msg:.skip 56
control:.skip 32
.section .note.GNU-stack,"",@progbits
