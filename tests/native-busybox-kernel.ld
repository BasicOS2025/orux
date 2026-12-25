/* SPDX-License-Identifier: GPL-2.0-only */
ENTRY(_start)
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 1M;
    kernel_start = .;
    .multiboot : { KEEP(*(.multiboot)) } :code
    .text : { *(.text .text.*) } :code
    .rodata : { *(.rodata .rodata.*) } :code
    . = ALIGN(4096);
    .data : { *(.data .data.*) } :data
    .bss : {
        . = ALIGN(64);
        win_state_begin = .;
        *(.bss.win_process)
        win_state_end = .;
        . = ALIGN(64);
        win_state_saved = .;
        . += win_state_end - win_state_begin;
        . = ALIGN(64);
        win_state_child = .;
        . += win_state_end - win_state_begin;
        *(.bss .bss.*) *(COMMON)
    } :data
    . = 0x02000000;
    .native_user_pool (NOLOAD) : { *(.native_user_pool) } :data
    kernel_end = .;
    /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
}
