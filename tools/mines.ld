SECTIONS {
  . = 0x401000;
  .text : { *(.entry) *(.text*) *(.rodata*) }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
