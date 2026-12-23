/* SPDX-License-Identifier: GPL-2.0-only */
/* Two real simultaneous DNS queries to QEMU's DHCP resolver. Receive
 * the second first; verify IDs, sender, port ownership and reuse. */
.section .text
.global _start
_start:
    call udp_socket
    mov %eax,%r12d
    call udp_socket
    mov %eax,%r13d
    mov %r12d,%edi
    lea wildcard(%rip),%rsi
    call bind_fd
    mov %r13d,%edi
    lea wildcard(%rip),%rsi
    call bind_fd
    mov $51,%eax
    mov %r12d,%edi
    lea name1(%rip),%rsi
    lea length1(%rip),%rdx
    syscall
    test %rax,%rax
    jne fail
    cmpw $2,name1(%rip)
    jne fail
    cmpw $0,name1+2(%rip)
    je fail
    cmpl $0,name1+4(%rip)
    jne fail
    mov $51,%eax
    mov %r13d,%edi
    lea name2(%rip),%rsi
    lea length2(%rip),%rdx
    syscall
    test %rax,%rax
    jne fail
    cmpw $2,name2(%rip)
    jne fail
    movzwl name2+2(%rip),%eax
    test %eax,%eax
    jz fail
    cmpw name1+2(%rip),%ax
    je fail
    call udp_socket
    mov %eax,%r14d
    mov $49,%eax
    mov %r14d,%edi
    lea name1(%rip),%rsi
    mov $16,%edx
    syscall
    cmp $-98,%rax
    jne fail
    mov %r14d,%edi
    call close_fd

    /* First endpoint is unconnected: sendto retains its real local port. */
    mov $44,%eax
    mov %r12d,%edi
    lea query1(%rip),%rsi
    mov $query1_end-query1,%edx
    xor %r10d,%r10d
    lea resolver(%rip),%r8
    mov $16,%r9d
    syscall
    cmp $query1_end-query1,%rax
    jne fail
    mov $52,%eax
    mov %r12d,%edi
    lea from(%rip),%rsi
    lea fromlen(%rip),%rdx
    syscall
    cmp $-107,%rax
    jne fail

    /* Second endpoint is connected to the same resolver. */
    mov $42,%eax
    mov %r13d,%edi
    lea resolver(%rip),%rsi
    mov $16,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $51,%eax
    mov %r13d,%edi
    lea local2(%rip),%rsi
    lea length2(%rip),%rdx
    syscall
    test %rax,%rax
    jne fail
    movzwl local2+2(%rip),%eax
    cmpw name2+2(%rip),%ax
    jne fail
    mov $44,%eax
    mov %r13d,%edi
    lea query2(%rip),%rsi
    mov $query2_end-query2,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    xor %r9d,%r9d
    syscall
    cmp $query2_end-query2,%rax
    jne fail

    mov %r13d,%edi
    mov $0x3512,%r15d
    call response
    mov %r12d,%edi
    mov $0x3412,%r15d
    call response
    mov %r12d,%edi
    call close_fd
    mov %r13d,%edi
    call close_fd
    call udp_socket
    mov %eax,%r14d
    mov %eax,%edi
    lea name1(%rip),%rsi
    call bind_fd
    mov %r14d,%edi
    call close_fd
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    mov $60,%eax
    syscall
udp_socket:
    mov $41,%eax
    mov $2,%edi
    mov $0x802,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    ret
bind_fd:
    mov $49,%eax
    mov $16,%edx
    syscall
    test %rax,%rax
    jne fail
    ret
close_fd:
    mov $3,%eax
    syscall
    test %rax,%rax
    jne fail
    ret
response:
    mov %edi,%ebx
    mov $400,%r14d
receive:
    movl $16,fromlen(%rip)
    mov $45,%eax
    mov %ebx,%edi
    lea packet(%rip),%rsi
    mov $1472,%edx
    xor %r10d,%r10d
    lea from(%rip),%r8
    lea fromlen(%rip),%r9
    syscall
    cmp $-11,%rax
    jne verify
    mov $35,%eax
    lea pause_time(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    dec %r14d
    jnz receive
    jmp fail
verify:
    cmp $12,%rax
    jl fail
    cmpw %r15w,packet(%rip)
    jne fail
    testb $0x80,packet+2(%rip)
    jz fail
    testb $0x0f,packet+3(%rip)
    jnz fail
    cmpw $0,packet+6(%rip)
    je fail
    cmpw $2,from(%rip)
    jne fail
    cmpw $0x3500,from+2(%rip)
    jne fail
    cmpl $0x0302000a,from+4(%rip)
    jne fail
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
wildcard:.short 2,0
         .zero 12
resolver:.short 2
         .byte 0,53,10,0,2,3
         .zero 8
query1:.byte 0x12,0x34,1,0,0,1,0,0,0,0,0,0,7
        .ascii "example"
        .byte 3
        .ascii "com"
        .byte 0,0,1,0,1
query1_end:
query2:.byte 0x12,0x35,1,0,0,1,0,0,0,0,0,0,7
        .ascii "example"
        .byte 3
        .ascii "com"
        .byte 0,0,1,0,1
query2_end:
.balign 8
pause_time:.quad 0,25000000
ok:.ascii "UDP_BIND_DEMUX_OK\n"
ok_end:
bad:.ascii "UDP_BIND_DEMUX_FAIL\n"
bad_end:
.section .data
length1:.long 16
length2:.long 16
fromlen:.long 16
.section .bss
.balign 8
name1:.skip 16
name2:.skip 16
local2:.skip 16
from:.skip 16
packet:.skip 1472
.section .note.GNU-stack,"",@progbits
