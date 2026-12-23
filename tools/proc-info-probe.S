/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae child
    lea root_stat(%rip),%rdi
    call read_proc
    cmpb $49,buf(%rip)
    jne fail
    cmpb $32,buf+1(%rip)
    jne fail
    cmpb $40,buf+2(%rip)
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
    lea child_stat(%rip),%rdi
    call read_proc
    cmpb $50,buf(%rip)
    jne fail
    cmpb $32,buf+1(%rip)
    jne fail
    mov %r12,%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    cmp %r12,%rax
    jne fail
    cmpl $0,result(%rip)
    jne fail
    mov $2,%eax
    lea child_stat(%rip),%rdi
    xor %esi,%esi
    xor %edx,%edx
    syscall
    cmp $-2,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
child:
    lea own_status(%rip),%rdi
    call read_proc
    cmpl $0x656d614e,buf(%rip)
    jne fail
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
read_proc:
    mov $2,%eax
    xor %esi,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,%ebx
    xor %eax,%eax
    mov %ebx,%edi
    lea buf(%rip),%rsi
    mov $256,%edx
    xor %r10d,%r10d
    syscall
    cmp $4,%rax
    jl fail
    cmp $256,%rax
    jae fail
    /* A second read must observe genuine EOF, independent of R10. */
    xor %eax,%eax
    mov %ebx,%edi
    lea eof_byte(%rip),%rsi
    mov $1,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jne fail
    mov $3,%eax
    mov %ebx,%edi
    syscall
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
root_stat:.asciz "/proc/1/stat"
child_stat:.asciz "/proc/2/stat"
own_status:.asciz "/proc/self/status"
.balign 8
delay:.quad 0,50000000
ok:.ascii "PROC_INFO_OK\n"
ok_end:
bad:.ascii "PROC_INFO_FAIL\n"
bad_end:
.section .bss
.balign 8
args:.skip 24
result:.skip 4
buf:.skip 256
eof_byte:.skip 1
.section .note.GNU-stack,"",@progbits
