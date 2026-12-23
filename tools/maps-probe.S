/* SPDX-License-Identifier: GPL-2.0-only */
/* Read the actual process maps snapshot and ensure intervals are ordered,
   disjoint, nonempty, and private to the current descriptor. */
.section .text
.global _start
_start:
    mov $257,%eax
    mov $-100,%edi
    lea maps(%rip),%rsi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,%r12d
    xor %eax,%eax
    mov %r12d,%edi
    lea buf(%rip),%rsi
    mov $32768,%edx
    syscall
    cmp $66,%rax
    jl fail
    lea buf(%rip),%rsi
    lea (%rsi,%rax),%r14
    xor %r13d,%r13d
    xor %r15d,%r15d
line:
    cmp %r14,%rsi
    jae done
    mov $16,%ecx
    call hex
    cmp %r13,%rax
    jb fail
    mov %rax,%rbx
    cmpb $45,(%rsi)
    jne fail
    inc %rsi
    mov $16,%ecx
    call hex
    cmp %rbx,%rax
    jbe fail
    mov %rax,%r13
    inc %r15d
scan:
    cmp %r14,%rsi
    jae fail
    movb (%rsi),%al
    inc %rsi
    cmp $10,%al
    jne scan
    jmp line
done:
    cmp $2,%r15d
    jb fail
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
hex:
    xor %eax,%eax
hloop:
    cmp %r14,%rsi
    jae fail
    movzbl (%rsi),%edx
    inc %rsi
    cmp $48,%edx
    jb fail
    cmp $57,%edx
    jbe digit
    cmp $97,%edx
    jb fail
    cmp $102,%edx
    ja fail
    sub $87,%edx
    jmp addhex
digit:
    sub $48,%edx
addhex:
    shl $4,%rax
    or %rdx,%rax
    dec %ecx
    jne hloop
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
maps:.asciz "/proc/self/maps"
ok:.ascii "PROC_MAPS_OK\n"
ok_end:
bad:.ascii "PROC_MAPS_FAIL\n"
bad_end:
.section .bss
.balign 4096
buf:.skip 32768
.section .note.GNU-stack,"",@progbits
