/* SPDX-License-Identifier: GPL-2.0-only */
/* A scheduled child grows a real MAP_SHARED file while another process
 * still maps its old page. Verify both mappings and newly added bytes. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae scheduled
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jnz root_wait
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    lea envp(%rip),%rdx
    mov $59,%eax
    syscall
    jmp fail
root_wait:
    mov %rax,%rdi
    call wait_ok
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    jmp report
scheduled:
    mov $2,%eax
    lea path(%rip),%rdi
    mov $0x242,%esi
    mov $0600,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov %r12,%rdi
    mov $4096,%esi
    mov $77,%eax
    syscall
    test %rax,%rax
    jne fail
    xor %edi,%edi
    mov $4096,%esi
    mov $3,%edx
    mov $1,%r10d
    mov %r12,%r8
    xor %r9d,%r9d
    mov $9,%eax
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    movb $0x41,(%r13)
    movb $0x42,4095(%r13)
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jnz parent
    mov %r12,%rdi
    mov $65536,%esi
    mov $77,%eax
    syscall
    test %rax,%rax
    jne fail
    cmpb $0x41,(%r13)
    jne fail
    cmpb $0x42,4095(%r13)
    jne fail
    movb $0x61,(%r13)
    xor %edi,%edi
    mov $65536,%esi
    mov $3,%edx
    mov $1,%r10d
    mov %r12,%r8
    xor %r9d,%r9d
    mov $9,%eax
    syscall
    test %rax,%rax
    js fail
    cmpb $0x61,(%rax)
    jne fail
    cmpb $0,65535(%rax)
    jne fail
    movb $0x62,65535(%rax)
    xor %edi,%edi
    jmp finish
parent:
    mov %rax,%rdi
    call wait_ok
    cmpb $0x61,(%r13)
    jne fail
    cmpb $0x42,4095(%r13)
    jne fail
    xor %edi,%edi
    mov $65536,%esi
    mov $3,%edx
    mov $1,%r10d
    mov %r12,%r8
    xor %r9d,%r9d
    mov $9,%eax
    syscall
    test %rax,%rax
    js fail
    cmpb $0x62,65535(%rax)
    jne fail
    xor %edi,%edi
    jmp finish
wait_ok:
    mov %rdi,%r14
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    mov $61,%eax
    syscall
    cmp %r14,%rax
    jne fail
    cmpl $0,status(%rip)
    jne fail
    ret
fail:
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    mov $1,%ebx
    jmp write
report:
    xor %ebx,%ebx
write:
    mov $1,%edi
    mov $1,%eax
    syscall
    mov %ebx,%edi
finish:
    mov $231,%eax
    syscall
.section .rodata
self:.asciz "/proc/self/exe"
mode:.asciz "scheduled"
path:.asciz "/tmp/basicos-shared-growth-probe"
ok:.ascii "SHARED_TMP_GROWTH_OK\n"
ok_end:
bad:.ascii "SHARED_TMP_GROWTH_FAIL\n"
bad_end:
.section .data
.balign 8
args:.quad self,mode,0
envp:.quad 0
.section .bss
status:.skip 4
.section .note.GNU-stack,"",@progbits
