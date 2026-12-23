/* SPDX-License-Identifier: GPL-2.0-only */
/* Native DHCP resolver presented to Linux ABI guests, without host overrides. */
.section .text
.global _start
_start:
    mov $257,%eax
    mov $-100,%edi
    lea conf(%rip),%rsi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,%r12d
    xor %eax,%eax
    mov %r12d,%edi
    lea buf(%rip),%rsi
    mov $64,%edx
    syscall
    cmp $12,%rax
    jl fail
    cmpl $0x656d616e,buf(%rip)
    jne fail
    cmpl $0x76726573,buf+4(%rip)
    jne fail
    cmpw $0x7265,buf+8(%rip)
    jne fail
    cmpb $32,buf+10(%rip)
    jne fail
    cmpb $48,buf+11(%rip)
    jb fail
    cmpb $57,buf+11(%rip)
    ja fail
    mov %rax,%r13
    mov $1,%eax
    mov $1,%edi
    lea buf(%rip),%rsi
    mov %r13,%rdx
    syscall
    mov $3,%eax
    mov %r12d,%edi
    syscall
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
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
conf:.asciz "/etc/resolv.conf"
ok:.ascii "DHCP_RESOLVER_OK\n"
ok_end:
bad:.ascii "DHCP_RESOLVER_FAIL\n"
bad_end:
.section .bss
buf:.skip 64
.section .note.GNU-stack,"",@progbits
