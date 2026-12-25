/* SPDX-License-Identifier: GPL-2.0-only */
ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
SECTIONS {
 . = 0x40000000;
 .text : { *(.text .text.*) *(.rodata .rodata.*) } :text
 . = 0x40002000;
 .data : { *(.data .data.*) *(.bss .bss.*) *(COMMON) } :data
 /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
}
