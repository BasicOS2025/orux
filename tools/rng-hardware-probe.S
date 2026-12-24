/* SPDX-License-Identifier: GPL-2.0-only */
/* Test real getrandom output without exposing entropy bytes. */
.section .text
.global _start
_start:
    mov $100,%r12d
loop:
    mov $318,%eax
    lea fresh(%rip),%rdi
    mov $256,%esi
    xor %edx,%edx
    syscall
    cmp $256,%rax
    jne fail
    xor %ecx,%ecx
    xor %eax,%eax
    xor %edx,%edx
    lea fresh(%rip),%rsi
    lea prev(%rip),%rdi
compare:
    mov (%rsi,%rcx,8),%r8
    or %r8,%rax
    mov (%rdi,%rcx,8),%r9
    xor %r8,%r9
    or %r9,%rdx
    mov %r8,(%rdi,%rcx,8)
    inc %ecx
    cmp $32,%ecx
    jne compare
    test %rax,%rax
    jz fail
    test %rdx,%rdx
    jz fail
    dec %r12d
    jne loop
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $okend-ok,%edx
    syscall
    xor %edi,%edi
    jmp done
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $badend-bad,%edx
    syscall
    mov $1,%edi
done:
    mov $231,%eax
    syscall
.section .rodata
ok:.ascii "RNG_HARDWARE_OK\n"
okend:
bad:.ascii "RNG_HARDWARE_FAIL\n"
badend:
.section .bss
.align 16
fresh:.zero 256
prev:.zero 256
.section .note.GNU-stack,"",@progbits
