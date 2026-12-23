/* SPDX-License-Identifier: GPL-2.0-only */
/* TCP edge must recur after an application drains the previous packet.
   Host test sends A, waits 600 ms, then sends B on 10.0.2.2:18092. */
.section .text
.global _start
_start:
    mov $41,%eax
    mov $2,%edi
    mov $0x801,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $42,%eax
    mov %r12,%rdi
    lea addr(%rip),%rsi
    mov $16,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $291,%eax
    xor %edi,%edi
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    mov $233,%eax
    mov %r13,%rdi
    mov $1,%esi
    mov %r12,%rdx
    lea event(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    call wait_read
    cmpb $65,bytebuf(%rip)
    jne fail
    mov $35,%eax
    lea sleep_time(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    call wait_read
    cmpb $66,bytebuf(%rip)
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea success(%rip),%rsi
    mov $success_end-success,%edx
    syscall
    xor %edi,%edi
    jmp finish
wait_read:
    mov $232,%eax
    mov %r13,%rdi
    lea result(%rip),%rsi
    mov $1,%edx
    mov $3000,%r10d
    syscall
    cmp $1,%rax
    jne fail
    testl $1,result(%rip)
    jz fail
    xor %eax,%eax
    mov %r12,%rdi
    lea bytebuf(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    ret
fail:
    mov $1,%eax
    mov $1,%edi
    lea failure(%rip),%rsi
    mov $failure_end-failure,%edx
    syscall
    mov $1,%edi
finish:
    mov $231,%eax
    syscall
.section .rodata
.balign 8
addr:.short 2
.byte 0x46,0xac,10,0,2,2
.quad 0
event:.long 0x80000001
.quad 0x4241
sleep_time:.quad 1,0
success:.ascii "TCP_EPOLL_EDGE_OK\n"
success_end:
failure:.ascii "TCP_EPOLL_EDGE_FAIL\n"
failure_end:
.section .bss
.balign 8
result:.zero 12
bytebuf:.byte 0
.section .note.GNU-stack,"",@progbits
