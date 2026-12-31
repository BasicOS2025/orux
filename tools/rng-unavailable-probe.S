/* SPDX-License-Identifier: GPL-2.0-only */
/* Run only on a disposable VM with no RDRAND, RDSEED or VirtIO RNG.
   Entropy must be unavailable, never silently substituted. */
.section .text
.global _start
_start:
    mov $318,%eax
    lea fresh(%rip),%rdi
    mov $256,%esi
    mov $1,%edx
    syscall
    cmp $-11,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp done
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
done:
    mov $231,%eax
    syscall
.section .rodata
ok:.ascii "RNG_UNAVAILABLE_EAGAIN_OK\n"
ok_end:
bad:.ascii "RNG_UNAVAILABLE_FAIL\n"
bad_end:
.section .bss
.align 16
fresh:.zero 256
.section .note.GNU-stack,"",@progbits
