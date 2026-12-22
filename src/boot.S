/* SPDX-License-Identifier: GPL-2.0-only */
/* GRUB enters both kernels in 32-bit protected mode. */
.set MAGIC, 0xe85250d6
.section .multiboot,"a"
.align 8
header:
    .long MAGIC, 0, header_end - header
    .long -(MAGIC + (header_end - header))
    .short 5, 1
    .long 20, 1024, 768, 32
    .long 0
    .short 0, 0
    .long 8
header_end:

.section .text
.code32
.global _start
_start:
    cli
    cld
    mov $stack_top, %esp
#ifdef __x86_64__
    mov %eax, %esi
    mov %ebx, %edi
    /* x86_64 identity maps 16 GiB. Only Multiboot usable RAM is
       allocator-owned; mapping PCI apertures is not allocating them. */
    mov $pd, %ebx
    mov $0x83, %eax
    xor %edx, %edx
    mov $8192, %ecx
1:
    mov %eax, (%ebx)
    mov %edx, 4(%ebx)
    add $8, %ebx
    add $0x200000, %eax
    adc $0, %edx
    loop 1b
    mov $pdpt, %ebx
    mov $pd, %eax
    or $3, %eax
    mov $16, %ecx
2:
    mov %eax, (%ebx)
    add $8, %ebx
    add $4096, %eax
    loop 2b
    mov $pdpt, %eax
    or $3, %eax
    mov %eax, pml4
    mov $pml4, %eax
    mov %eax, %cr3
    mov %cr4, %eax
    or $0x620, %eax
    mov %eax, %cr4
    mov $0xc0000080, %ecx
    rdmsr
    or $0x100, %eax
    wrmsr
    lgdt gdt_ptr
    mov %cr0, %eax
    and $~0x0c, %eax
    or $0x80000002, %eax
    mov %eax, %cr0
    ljmp $8, $long_mode

.code64
long_mode:
    ldmxcsr default_mxcsr(%rip)
    mov $16, %eax
    mov %eax, %ds
    mov %eax, %es
    mov %eax, %ss
    call kernel_main
#else
    sub $8, %esp
    push %eax
    push %ebx
    call kernel_main
#endif
halt:
    cli
    hlt
    jmp halt

#ifdef __x86_64__
.align 8
default_mxcsr: .long 0x1f80
.align 8
gdt:
    .quad 0, 0x00af9a000000ffff, 0x00cf92000000ffff
gdt_end:
gdt_ptr:
    .word gdt_end - gdt - 1
    .long gdt
#endif

.section .bss
.align 4096
#ifdef __x86_64__
.global pml4
pml4: .skip 4096
pdpt: .skip 4096
pd:   .skip 65536
#endif
.align 16
stack_bottom: .skip 262144
stack_top:
.section .note.GNU-stack,"",@progbits
