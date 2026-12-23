/* SPDX-License-Identifier: GPL-2.0-only */
/* Distinct live tmpfs inode identities, dynamic fstat/statx sizes, rename
 * and unlink lifetime, and real process-associated POSIX range locks. */
.section .text
.global _start
_start:
    lea a_path(%rip),%rdi
    call open_rw
    mov %eax,%r12d
    lea b_path(%rip),%rdi
    call open_rw
    mov %eax,%r13d
    lea a_path(%rip),%rdi
    call open_rw
    mov %eax,%r14d
    mov %r12d,%edi
    lea stat_a(%rip),%rsi
    call fstat_fd
    mov %r13d,%edi
    lea stat_b(%rip),%rsi
    call fstat_fd
    mov %r14d,%edi
    lea stat_dup(%rip),%rsi
    call fstat_fd
    mov stat_a+8(%rip),%rbx
    test %rbx,%rbx
    jz fail
    cmp stat_b+8(%rip),%rbx
    je fail
    cmp stat_dup+8(%rip),%rbx
    jne fail
    mov $1,%eax
    mov %r12d,%edi
    lea contents(%rip),%rsi
    mov $4,%edx
    syscall
    cmp $4,%rax
    jne fail
    mov %r14d,%edi
    lea stat_dup(%rip),%rsi
    call fstat_fd
    cmpq $4,stat_dup+48(%rip)
    jne fail
    mov $82,%eax
    lea a_path(%rip),%rdi
    lea rename_path(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    mov $4,%eax
    lea rename_path(%rip),%rdi
    lea stat_dup(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    cmp stat_dup+8(%rip),%rbx
    jne fail
    cmpq $4,stat_dup+48(%rip)
    jne fail

    mov %r12d,%edi
    mov $6,%esi
    lea lock_main(%rip),%rdx
    call fcntl
    test %rax,%rax
    jne fail
    xor %r15d,%r15d
    call fork_wait
    /* Close another open descriptor: POSIX locks of this process release. */
    mov $3,%eax
    mov %r14d,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $1,%r15d
    call fork_wait

    mov $87,%eax
    lea rename_path(%rip),%rdi
    syscall
    test %rax,%rax
    jne fail
    mov %r12d,%edi
    lea stat_dup(%rip),%rsi
    call fstat_fd
    cmp stat_dup+8(%rip),%rbx
    jne fail
    cmpq $0,stat_dup+16(%rip)
    jne fail
    mov $332,%eax
    mov %r12d,%edi
    lea empty(%rip),%rsi
    mov $0x1000,%edx
    mov $0x7ff,%r10d
    lea statx_buf(%rip),%r8
    syscall
    test %rax,%rax
    jne fail
    cmp statx_buf+32(%rip),%rbx
    jne fail
    cmpq $4,statx_buf+40(%rip)
    jne fail
    cmpl $0,statx_buf+16(%rip)
    jne fail
    lea rename_path(%rip),%rdi
    call open_rw
    mov %eax,%edi
    lea stat_dup(%rip),%rsi
    call fstat_fd
    cmp stat_dup+8(%rip),%rbx
    je fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success

open_rw:
    mov $2,%eax
    mov $66,%esi
    mov $384,%edx
    syscall
    test %rax,%rax
    js fail
    ret
fstat_fd:
    mov $5,%eax
    syscall
    test %rax,%rax
    jne fail
    ret
fcntl:
    mov $72,%eax
    syscall
    ret
fork_wait:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz child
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
    ret
child:
    mov %r12d,%edi
    mov $6,%esi
    lea lock_main(%rip),%rdx
    call fcntl
    test %r15d,%r15d
    jnz second
    cmp $-11,%rax
    jne fail
    mov %r12d,%edi
    mov $5,%esi
    lea lock_query(%rip),%rdx
    call fcntl
    test %rax,%rax
    jne fail
    cmpw $1,lock_query(%rip)
    jne fail
    cmpl $1,lock_query+24(%rip)
    jne fail
    mov %r12d,%edi
    mov $6,%esi
    lea lock_other(%rip),%rdx
    call fcntl
    test %rax,%rax
    jne fail
    jmp success
second:
    test %rax,%rax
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
a_path:.asciz "/tmp/inode-a"
b_path:.asciz "/tmp/inode-b"
rename_path:.asciz "/tmp/inode-a-renamed"
empty:.asciz ""
contents:.ascii "abcd"
ok:.ascii "PROFILE_FILE_OK\n"
ok_end:
bad:.ascii "PROFILE_FILE_FAIL\n"
bad_end:
.section .data
.balign 8
lock_main:.short 1,0
          .long 0
          .quad 0,100
          .long 0,0
lock_query:.short 1,0
           .long 0
           .quad 0,100
           .long 0,0
lock_other:.short 0,0
           .long 0
           .quad 200,10
           .long 0,0
.section .bss
.balign 8
stat_a:.skip 144
stat_b:.skip 144
stat_dup:.skip 144
statx_buf:.skip 256
result:.skip 4
.section .note.GNU-stack,"",@progbits
