/* SPDX-License-Identifier: GPL-2.0-only */
/* An exited child transfers a real >64KiB memfd from its own high arena.
 * Repeated process allocation must never zero the surviving descriptor. */
.section .text
.global _start
_start:
    cmpq $3,(%rsp)
    jae pinned_child
    cmpq $2,(%rsp)
    jae success
    mov $53,%eax
    mov $1,%edi
    mov $5,%esi
    xor %edx,%edx
    lea pair(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    mov $1,%r12d
    call spawn
    mov %rax,%rdi
    call wait_child
    lea received_byte(%rip),%rax
    mov %rax,iov(%rip)
    movq $1,iov+8(%rip)
    lea iov(%rip),%rax
    mov %rax,msg+16(%rip)
    movq $1,msg+24(%rip)
    lea control(%rip),%rax
    mov %rax,msg+32(%rip)
    movq $24,msg+40(%rip)
    mov $47,%eax
    mov pair(%rip),%edi
    lea msg(%rip),%rsi
    xor %edx,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpl $1,control+8(%rip)
    jne fail
    cmpl $1,control+12(%rip)
    jne fail
    mov control+16(%rip),%r14d
    xor %r12d,%r12d
    mov $6,%r13d
repeat:
    call spawn
    mov %rax,%rdi
    call wait_child
    mov $17,%eax
    mov %r14d,%edi
    lea readback(%rip),%rsi
    mov $8,%edx
    xor %r10d,%r10d
    syscall
    cmp $8,%rax
    jne fail
    mov marker(%rip),%rax
    cmp %rax,readback(%rip)
    jne fail
    dec %r13d
    jnz repeat
    mov $3,%eax
    mov %r14d,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea done(%rip),%rsi
    mov $done_end-done,%edx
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
    jnz return
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
    movq $0,24(%rsi)
    test %r12d,%r12d
    jz exec
    lea pin(%rip),%rax
    mov %rax,16(%rsi)
exec:
    mov $59,%eax
    xor %edx,%edx
    syscall
    jmp fail
return:
    ret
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
pinned_child:
    mov $319,%eax
    lea name(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    js fail
    mov %eax,%r15d
    mov $77,%eax
    mov %r15d,%edi
    mov $131072,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $18,%eax
    mov %r15d,%edi
    lea marker(%rip),%rsi
    mov $8,%edx
    xor %r10d,%r10d
    syscall
    cmp $8,%rax
    jne fail
    lea payload(%rip),%rax
    mov %rax,iov(%rip)
    movq $1,iov+8(%rip)
    lea iov(%rip),%rax
    mov %rax,msg+16(%rip)
    movq $1,msg+24(%rip)
    lea control(%rip),%rax
    mov %rax,msg+32(%rip)
    movq $24,msg+40(%rip)
    movq $20,control(%rip)
    movl $1,control+8(%rip)
    movl $1,control+12(%rip)
    mov %r15d,control+16(%rip)
    mov $46,%eax
    mov $4,%edi
    lea msg(%rip),%rsi
    xor %edx,%edx
    syscall
    cmp $1,%rax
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
self:.asciz "/proc/self/exe"
mode:.asciz "--type=renderer"
pin:.asciz "pin"
name:.asciz "pin-test"
payload:.byte 0x42
.balign 8
marker:.quad 0x7b10a3c94e8d225f
done:.ascii "HIGH_MEMORY_PIN_OK\n"
done_end:
bad:.ascii "HIGH_MEMORY_PIN_FAIL\n"
bad_end:
.section .bss
.balign 8
args:.skip 32
pair:.skip 8
result:.skip 4
.balign 8
readback:.skip 8
received_byte:.skip 1
iov:.skip 16
msg:.skip 56
control:.skip 24
.section .note.GNU-stack,"",@progbits
