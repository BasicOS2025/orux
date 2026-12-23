/* SPDX-License-Identifier: GPL-2.0-only */
/* Reserve 512MiB executable guest VA without consuming real RAM up front.
 * Execute actual interpreted JIT bytes, verify fork isolation and NX after
 * mprotect, and measure genuine physical commitment through sysinfo. */
.section .text
.global _start
_start:
    call free_ram
    mov %rax,%r15
    mov $9,%eax
    xor %edi,%edi
    mov $0x20000000,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $10,%eax
    mov %r12,%rdi
    mov $0x20000000,%esi
    mov $7,%edx
    syscall
    test %rax,%rax
    jne fail
    call free_ram
    cmp %r15,%rax
    jne fail
    movabs $0x9090c312345678b8,%rax
    mov %rax,(%r12)
    mov %rax,0x1ff00000(%r12)
    cmpq $0,0x10000000(%r12)
    jne fail
    call *%r12
    cmp $0x12345678,%eax
    jne fail
    lea 0x1ff00000(%r12),%r13
    call *%r13
    cmp $0x12345678,%eax
    jne fail
    call free_ram
    sub %rax,%r15
    cmp $0,%r15
    jle fail
    cmp $0x100000,%r15
    ja fail
    call fork
    test %rax,%rax
    js fail
    jnz parent
    movabs $0x9090c387654321b8,%rax
    mov %rax,(%r12)
    call *%r12
    cmp $0x87654321,%eax
    jne fail
    jmp success
parent:
    mov %rax,%rdi
    call wait_one
    cmpl $0,status(%rip)
    jne fail
    call *%r12
    cmp $0x12345678,%eax
    jne fail
    call fork
    test %rax,%rax
    js fail
    jnz nx_parent
    mov $10,%eax
    mov %r12,%rdi
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne success
    call *%r12
    /* If the JIT instruction wrongly executes without X, exit zero. */
    jmp success
nx_parent:
    mov %rax,%rdi
    call wait_one
    cmpl $4,status(%rip)
    jne fail
    call *%r12
    cmp $0x12345678,%eax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
success:
    xor %edi,%edi
    mov $60,%eax
    syscall
fork:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    ret
wait_one:
    mov $61,%eax
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    ret
free_ram:
    mov $99,%eax
    lea sysbuf(%rip),%rdi
    syscall
    test %rax,%rax
    jne fail
    mov sysbuf+40(%rip),%rax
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
ok:.ascii "JIT_LAZY_OK\n"
ok_end:
bad:.ascii "JIT_LAZY_FAIL\n"
bad_end:
.section .bss
.balign 8
sysbuf:.skip 112
status:.skip 4
.section .note.GNU-stack,"",@progbits
