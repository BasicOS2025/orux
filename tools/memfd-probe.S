/* SPDX-License-Identifier: GPL-2.0-only */
/* Dynamic ELF with actual Linux loader; reproduce Chrome shared memfd I/O. */
.section .text
.global _start
_start:
    /* Actual aligned non-temporal SSE2 store, preserving both lanes. */
    movdqa nt_source(%rip),%xmm0
    movntdq %xmm0,nt_output(%rip)
    sfence
    mov nt_output(%rip),%rax
    cmp nt_source(%rip),%rax
    jne fail
    mov nt_output+8(%rip),%rax
    cmp nt_source+8(%rip),%rax
    jne fail
    /* Actual x86-64 flag stack round-trip and DF control. */
    pushq $0x246
    popfq
    pushfq
    pop %rax
    and $0x8c5,%eax
    cmp $0x44,%eax
    jne fail
    std
    pushfq
    pop %rax
    test $0x400,%eax
    jz fail
    cld
    pushfq
    pop %rax
    test $0x400,%eax
    jnz fail
    /* Segment selector reads used by the Chrome crash-context capture. */
    pushq $-1
    mov %cs,0(%rsp)
    mov %gs,2(%rsp)
    mov %fs,4(%rsp)
    pop %rax
    movabs $0xffff000000000033,%rcx
    cmp %rcx,%rax
    jne fail
    mov $-1,%eax
    mov %ss,%ax
    cmp $0xffff002b,%eax
    jne fail
    mov %cs,%eax
    cmp $0x33,%eax
    jne fail
    mov $2,%eax
    lea null(%rip),%rdi
    xor %esi,%esi
    xor %edx,%edx
    syscall
    cmp $3,%rax
    jne fail
    mov $319,%eax
    lea name(%rip),%rdi
    mov $11,%esi
    syscall
    cmp $4,%rax
    jne fail
    mov $77,%eax
    mov $4,%edi
    mov $0x10020,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $18,%eax
    mov $4,%edi
    lea data(%rip),%rsi
    mov $4,%edx
    xor %r10d,%r10d
    syscall
    cmp $4,%rax
    jne fail
    mov $72,%eax
    mov $4,%edi
    mov $1033,%esi
    mov $7,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $257,%eax
    mov $-100,%edi
    lea proc(%rip),%rsi
    mov $0x80000,%edx
    xor %r10d,%r10d
    syscall
    cmp $5,%rax
    jne fail
    mov $9,%eax
    xor %edi,%edi
    mov $0x10020,%esi
    mov $3,%edx
    mov $1,%r10d
    movabs $0x0000000500000004,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov (%rax),%eax
    cmp $0x5845524f,%eax
    jne fail
    /* Native guest credentials are distinct from the privileged kernel. */
    mov $102,%eax
    syscall
    cmp $1000,%rax
    jne fail
    mov $105,%eax
    xor %edi,%edi
    syscall
    cmp $-1,%rax
    jne fail
    /* Existing regular file: readlink must be EINVAL, including readlinkat with
       a zero-extended negative AT_FDCWD. Qt canonicalizes plugin paths this way. */
    mov $89,%eax
    lea loader(%rip),%rdi
    lea scratch(%rip),%rsi
    mov $64,%edx
    syscall
    cmp $-22,%rax
    jne fail
    mov $267,%eax
    mov $-100,%edi
    lea relative_loader(%rip),%rsi
    lea scratch(%rip),%rdx
    mov $64,%r10d
    syscall
    cmp $-22,%rax
    jne fail
    /* Futex wake-op atomic ADD(1), compare old word == 5. */
    mov $5,futex2(%rip)
    mov $202,%eax
    lea futex1(%rip),%rdi
    mov $133,%esi
    mov $1,%edx
    mov $1,%r10d
    lea futex2(%rip),%r8
    mov $0x10001005,%r9d
    syscall
    test %rax,%rax
    jne fail
    cmpl $6,futex2(%rip)
    jne fail
    mov $0xffffffff,%ebx
    mov %rbx,%rax
    mov $0xff00ff01,%ecx
    imul %rcx,%rax
    shr $0x28,%rax
    mov %eax,%ecx
    shl $8,%ecx
    add %eax,%ecx
    mov %ebx,%r15d
    sub %ecx,%r15d
    cmp $0,%r15
    jne fail
    mov $0x12345678,%ebx
    mov %rbx,%rax
    mov $0xff00ff01,%ecx
    imul %rcx,%rax
    shr $0x28,%rax
    mov %eax,%ecx
    shl $8,%ecx
    add %eax,%ecx
    mov %ebx,%r15d
    sub %ecx,%r15d
    cmp $68,%r15
    jne fail
    mov $0xabcdef01,%ebx
    mov %rbx,%rax
    mov $0xff00ff01,%ecx
    imul %rcx,%rax
    shr $0x28,%rax
    mov %eax,%ecx
    shl $8,%ecx
    add %eax,%ecx
    mov %ebx,%r15d
    sub %ecx,%r15d
    cmp $53,%r15
    jne fail
    mov $0x80000000,%ebx
    mov %rbx,%rax
    mov $0xff00ff01,%ecx
    imul %rcx,%rax
    shr $0x28,%rax
    mov %eax,%ecx
    shl $8,%ecx
    add %eax,%ecx
    mov %ebx,%r15d
    sub %ecx,%r15d
    cmp $129,%r15
    jne fail
    mov $0xd5a00,%ebx
    mov %rbx,%rax
    mov $0xff00ff01,%ecx
    imul %rcx,%rax
    shr $0x28,%rax
    mov %eax,%ecx
    shl $8,%ecx
    add %eax,%ecx
    mov %ebx,%r15d
    sub %ecx,%r15d
    cmp $180,%r15
    jne fail
    mov $0x0,%ebx
    mov %rbx,%rax
    mov $0xff00ff01,%ecx
    imul %rcx,%rax
    shr $0x28,%rax
    mov %eax,%ecx
    shl $8,%ecx
    add %eax,%ecx
    mov %ebx,%r15d
    sub %ecx,%r15d
    cmp $0,%r15
    jne fail
    /* Canonical x86-64 TLSGD sequence uses redundant operand prefixes. */
    .byte 0x66
    lea loader(%rip),%rdi
    lea loader(%rip),%rsi
    cmp %rsi,%rdi
    jne fail
    .byte 0x66,0x66,0x48
    call tls_prefix_probe
    cmp $0x37,%eax
    jne fail
    /* High anonymous reservation: discarded pages must read zero even
       after protection was removed, as PartitionAlloc expects. */
    mov $9,%eax
    movabs $0x4000000000,%rdi
    mov $8192,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $10,%eax
    mov %r12,%rdi
    mov $8192,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movl $0x11223344,(%r12)
    movl $0x55667788,4096(%r12)
    mov $28,%eax
    mov %r12,%rdi
    mov $4096,%esi
    mov $4,%edx
    syscall
    test %rax,%rax
    jne fail
    cmpl $0,(%r12)
    jne fail
    cmpl $0x55667788,4096(%r12)
    jne fail
    mov $10,%eax
    mov %r12,%rdi
    mov $8192,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $28,%eax
    mov %r12,%rdi
    mov $8192,%esi
    mov $4,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $10,%eax
    mov %r12,%rdi
    mov $8192,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    cmpl $0,4096(%r12)
    jne fail
    /* Crashpad enumerates the current guest's real descriptor table. */
    mov $2,%eax
    lea proc_dir(%rip),%rdi
    mov $0x90000,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r11
    push %r11
    mov %rax,%rdi
    mov $217,%eax
    lea scratch(%rip),%rsi
    mov $64,%edx
    syscall
    test %rax,%rax
    jle fail
    cmpb $4,scratch+18(%rip)
    jne fail
    cmpb $46,scratch+19(%rip)
    jne fail
    pop %rdi
    mov $3,%eax
    syscall
    test %rax,%rax
    jne fail
    /* CPUID exposes no CET; RDSSPQ must preserve the destination. */
    movabs $0x1122334455667788,%rax
    .byte 0xf3,0x48,0x0f,0x1e,0xc8
    movabs $0x1122334455667788,%rdi
    cmp %rdi,%rax
    jne fail
    /* LXQt uses operand-size-prefixed MOVSX/MOVZX with extended registers. */
    movabs $0x1122334455667788,%r8
    lea signed_byte(%rip),%rsi
    movsbw (%rsi),%r8w
    movabs $0x112233445566ff80,%rax
    cmp %rax,%r8
    jne fail
    movzbw (%rsi),%r8w
    movabs $0x1122334455660080,%rax
    cmp %rax,%r8
    jne fail
    mov $0x12348000,%eax
    movsbw %ah,%bx
    cmpw $0xff80,%bx
    jne fail
    /* glibc uses operand-size-prefixed TEST AX,imm16. */
    mov $0x12340003,%eax
    testw $0x7f8,%ax
    jne fail
    cmpl $0x12340003,%eax
    jne fail
    mov $0x123407f8,%eax
    testw $0x7f8,%ax
    je fail
    cmpl $0x123407f8,%eax
    jne fail
    /* Two clients may connect to the same virtual Wayland listener.
       A connected client is never a server binding. */
    mov $41,%eax
    mov $1,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    mov $42,%eax
    mov %r13,%rdi
    lea wl_addr(%rip),%rsi
    mov $wl_addr_end-wl_addr,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $41,%eax
    mov $1,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r14
    mov $42,%eax
    mov %r14,%rdi
    lea wl_addr(%rip),%rsi
    mov $wl_addr_end-wl_addr,%edx
    syscall
    test %rax,%rax
    jne fail
    /* Bind real seat and retrieve the compositor-supplied keymap FD. */
    mov $1,%eax
    mov %r13,%rdi
    lea seat_requests(%rip),%rsi
    mov $seat_requests_end-seat_requests,%edx
    syscall
    cmp $seat_requests_end-seat_requests,%rax
    jne fail
    lea seat_events(%rip),%rax
    mov %rax,seat_iov(%rip)
    movq $1024,seat_iov+8(%rip)
    lea seat_iov(%rip),%rax
    mov %rax,seat_msg+16(%rip)
    movq $1,seat_msg+24(%rip)
    lea seat_control(%rip),%rax
    mov %rax,seat_msg+32(%rip)
    movq $32,seat_msg+40(%rip)
    mov $47,%eax
    mov %r13,%rdi
    lea seat_msg(%rip),%rsi
    xor %edx,%edx
    syscall
    test %rax,%rax
    jle fail
    cmpq $20,seat_control(%rip)
    jne fail
    cmpl $1,seat_control+8(%rip)
    jne fail
    cmpl $1,seat_control+12(%rip)
    jne fail
    mov seat_control+16(%rip),%edi
    mov %edi,seat_fd(%rip)
    xor %eax,%eax
    lea scratch(%rip),%rsi
    mov $32,%edx
    syscall
    cmp $32,%rax
    jne fail
    cmpl $0x5f626b78,scratch(%rip)
    jne fail
    cmpl $0x6d79656b,scratch+4(%rip)
    jne fail
    mov $9,%eax
    xor %edi,%edi
    mov $4096,%esi
    mov $1,%edx
    mov $2,%r10d
    mov seat_fd(%rip),%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    cmpl $0x5f626b78,(%rax)
    jne fail
    mov %rax,%rdi
    mov $11,%eax
    mov $4096,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $3,%eax
    mov seat_fd(%rip),%edi
    syscall
    test %rax,%rax
    jne fail
    mov $3,%eax
    mov %r13,%rdi
    syscall
    test %rax,%rax
    jne fail
    mov $3,%eax
    mov %r14,%rdi
    syscall
    test %rax,%rax
    jne fail
    /* Real namespace object exists and has a process-specific inode link. */
    mov $21,%eax
    lea user_ns_path(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $89,%eax
    lea user_ns_path(%rip),%rdi
    lea scratch(%rip),%rsi
    mov $64,%edx
    syscall
    cmp $8,%rax
    jne fail
    cmpl $0x72657375,scratch(%rip)
    jne fail
    cmpb $49,scratch+6(%rip)
    jne fail
    /* Namespace init sees PID 1, no parent, and no network sockets. */
    mov $56,%eax
    mov $0x70000011,%edi
    lea ns_child_stack_end(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz pid_parent
    mov $39,%eax
    syscall
    cmp $1,%eax
    jne fail
    mov $110,%eax
    syscall
    test %eax,%eax
    jne fail
    mov $41,%eax
    mov $2,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    cmp $-101,%rax
    jne fail
    xor %edi,%edi
    mov $60,%eax
    syscall
pid_parent:
    cmp $2,%eax
    jl fail
    mov %eax,%edi
    mov $61,%eax
    lea child_status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,child_status(%rip)
    jne fail
    mov $157,%eax
    mov $38,%edi
    mov $1,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    jne fail
    lea sec_code(%rip),%rax
    mov %rax,sec_prog+8(%rip)
    movw $4,sec_prog(%rip)
    mov $317,%eax
    mov $1,%edi
    xor %esi,%esi
    lea sec_prog(%rip),%rdx
    syscall
    test %rax,%rax
    jne fail
    mov $39,%eax
    syscall
    cmp $-1,%rax
    jne fail
    mov $102,%eax
    syscall
    cmp $1000,%eax
    jne fail
    /* A genuine /proc mount view contains self and the current task list. */
    mov $2,%eax
    lea proc_root(%rip),%rdi
    mov $0x90000,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r14
    mov $262,%eax
    mov %r14,%rdi
    lea proc_task_rel_slash(%rip),%rsi
    lea task_stat(%rip),%rdx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jne fail
    cmpq $3,task_stat+16(%rip)
    jne fail
    mov $257,%eax
    mov %r14,%rdi
    lea proc_task_rel(%rip),%rsi
    mov $0x90000,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    mov $217,%eax
    mov %r13,%rdi
    lea scratch(%rip),%rsi
    mov $64,%edx
    syscall
    test %rax,%rax
    jle fail
    mov $3,%eax
    mov %r13,%rdi
    syscall
    test %rax,%rax
    jne fail
    mov $3,%eax
    mov %r14,%rdi
    syscall
    test %rax,%rax
    jne fail
    /* Chrome's ForkWithFlags(CLONE_NEWUSER) gives the child a private stack. */
    mov $56,%eax
    mov $0x10000011,%edi
    lea ns_child_stack_end(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz ns_parent
    mov $102,%eax
    syscall
    cmp $65534,%eax
    jne fail
    xor %edi,%edi
    mov $60,%eax
    syscall
ns_parent:
    mov %eax,%edi
    mov $61,%eax
    lea child_status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,child_status(%rip)
    jne fail
    /* A private user namespace maps only its parent identity. */
    mov $272,%eax
    mov $0x10000000,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $102,%eax
    syscall
    cmp $65534,%eax
    jne fail
    mov $89,%eax
    lea user_ns_path(%rip),%rdi
    lea scratch(%rip),%rsi
    mov $64,%edx
    syscall
    cmp $8,%rax
    jl fail
    cmpq $8,%rax
    jne uid_namespace_changed
    cmpb $49,scratch+6(%rip)
    je fail
uid_namespace_changed:
    mov $2,%eax
    lea uid_map(%rip),%rdi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $1,%eax
    mov %r12,%rdi
    lea uid_data(%rip),%rsi
    mov $uid_data_end-uid_data,%edx
    syscall
    cmp $uid_data_end-uid_data,%rax
    jne fail
    mov $102,%eax
    syscall
    cmp $0,%eax
    jne fail
    /* GID mapping requires permanent setgroups deny. */
    mov $2,%eax
    lea setgroups_path(%rip),%rdi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    mov $1,%eax
    mov %r13,%rdi
    lea deny_data(%rip),%rsi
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
    mov %rax,%r13
    mov $1,%eax
    mov %r13,%rdi
    lea uid_data(%rip),%rsi
    mov $uid_data_end-uid_data,%edx
    syscall
    cmp $uid_data_end-uid_data,%rax
    jne fail
    mov $104,%eax
    syscall
    cmp $0,%eax
    jne fail
    mov $272,%eax
    mov $0x40000000,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $41,%eax
    mov $2,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    cmp $-101,%rax
    jne fail
    /* Drop all namespace-local capabilities then enter a nested user ns. */
    movl $0x20080522,cap_header(%rip)
    mov $126,%eax
    lea cap_header(%rip),%rdi
    lea caps_zero(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    mov $272,%eax
    mov $0x10000000,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $102,%eax
    syscall
    cmp $65534,%eax
    jne fail
    /* Retain a real proc-root descriptor for limited metadata audit. */
    mov $2,%eax
    lea proc_root(%rip),%rdi
    mov $0x90000,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r14
    /* A real shared-FS vfork helper seals the parent's root to empty fdinfo. */
    mov $56,%eax
    mov $0x4311,%edi
    lea ns_child_stack_end(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz sealed_parent
    mov $161,%eax
    lea fdinfo_root(%rip),%rdi
    syscall
    test %rax,%rax
    jne fail
    mov $80,%eax
    lea root_path(%rip),%rdi
    syscall
    test %rax,%rax
    jne fail
    xor %edi,%edi
    mov $60,%eax
    syscall
sealed_parent:
    mov %rax,%rdi
    mov $61,%eax
    lea child_status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,child_status(%rip)
    jne fail
    mov $262,%eax
    mov %r14,%rdi
    lea proc_task_rel_slash(%rip),%rsi
    lea task_stat(%rip),%rdx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jne fail
    cmpq $3,task_stat+16(%rip)
    jne fail
    mov $257,%eax
    mov %r14,%rdi
    lea proc_task_rel_slash(%rip),%rsi
    mov $0x90000,%edx
    xor %r10d,%r10d
    syscall
    cmp $-2,%rax
    jne fail
    mov $3,%eax
    mov %r14,%rdi
    syscall
    test %rax,%rax
    jne fail
    mov $2,%eax
    lea loader(%rip),%rdi
    xor %esi,%esi
    xor %edx,%edx
    syscall
    cmp $-2,%rax
    jne fail
    /* Network restriction remains in the nested namespace. */
    mov $41,%eax
    mov $2,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    cmp $-101,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp exit
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
exit:
    mov $60,%eax
    syscall
tls_prefix_probe:
    mov $0x37,%eax
    ret
.section .rodata
null:.asciz "/dev/null"
proc:.asciz "/proc/self/fd/4"
name:.asciz "orux-shared"
loader:.asciz "/lib64/ld-linux-x86-64.so.2"
relative_loader:.asciz "lib64/ld-linux-x86-64.so.2"
data:.long 0x5845524f
ok:.ascii "MEMFD_MMAP_OK\n"
ok_end:
bad:.ascii "MEMFD_MMAP_FAIL\n"
bad_end:
user_ns_path:.asciz "/proc/self/ns/user"
fdinfo_root:.asciz "/proc/self/fdinfo/"
root_path:.asciz "/"
proc_root:.asciz "/proc/"
proc_task_rel:.asciz "self/task"
proc_task_rel_slash:.asciz "self/task/"
setgroups_path:.asciz "/proc/self/setgroups"
gid_map:.asciz "/proc/self/gid_map"
deny_data:.ascii "deny\n"
uid_map:.asciz "/proc/self/uid_map"
uid_data:.ascii "0 1000 1\n"
uid_data_end:
signed_byte:.byte 0x80
proc_dir:.asciz "/proc/self/fd"
wl_addr:.short 1
.asciz "/tmp/orux-wayland-0"
wl_addr_end:
.balign 4
seat_requests:
.long 1,0x000c0001,2
.long 2,0x00200000,6,8
.asciz "wl_seat"
.balign 4
.long 4,3
.long 3,0x000c0001,4
seat_requests_end:
.balign 8
sec_code:
    .short 0x20
    .byte 0,0
    .long 0
    .short 0x15
    .byte 0,1
    .long 39
    .short 6
    .byte 0,0
    .long 0x50001
    .short 6
    .byte 0,0
    .long 0x7fff0000
.section .bss
scratch:.skip 64
.balign 8
seat_events:.skip 1024
seat_iov:.skip 16
seat_msg:.skip 56
seat_control:.skip 32
seat_fd:.skip 4
.balign 8
sec_prog:.skip 16
.balign 8
cap_header:.skip 8
caps_zero:.skip 24
.balign 16
child_status:.skip 4
.balign 8
task_stat:.skip 144
.balign 16
ns_child_stack:.skip 8192
ns_child_stack_end:
.balign 4
futex1:.skip 4
futex2:.skip 4
.section .note.GNU-stack,"",@progbits

.section .rodata
.balign 16
nt_source:.quad 0x0123456789abcdef,0xfedcba9876543210
.section .bss
.balign 16
nt_output:.skip 16
