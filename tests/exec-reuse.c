/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/exec_reuse.h"
#include <assert.h>
#include <stdio.h>
#define MIB(n) ((size_t)(n)<<20)
int main(void){
    assert(elf_exec_reuse_capacity(MIB(266),MIB(284),MIB(512),MIB(163))==MIB(228));
    assert(elf_exec_reuse_capacity(MIB(184),MIB(284),MIB(512),MIB(163))==MIB(184));
    /* Chrome's real alias window is larger than the chosen 512 MiB
       process budget. Cap the old private reservation at 228 MiB. */
    assert(elf_exec_reuse_capacity(MIB(228),MIB(284),MIB(2048),MIB(163))==MIB(228));
    assert(!elf_exec_reuse_capacity(MIB(101),MIB(284),MIB(512),MIB(163)));
    assert(!elf_exec_reuse_capacity(MIB(266),MIB(350),MIB(512),MIB(163)));
    assert(!elf_exec_reuse_capacity(MIB(266),MIB(512),MIB(512),MIB(163)));
    assert(!elf_exec_reuse_capacity(MIB(266),0,MIB(512),MIB(163)));
    assert(elf_exec_reuse_capacity(MIB(266)+17,MIB(284),MIB(512)-1,MIB(163))==MIB(228)-4096);
    /* A real V134 LXQt exec reported 11 MiB with 200 MiB root free,
       64 MiB reserve and 128 MiB minimum. Admit the complete minimum. */
    assert(elf_exec_low_capacity(MIB(11),MIB(200),MIB(64),MIB(128))==MIB(128));
    assert(elf_exec_low_capacity(MIB(11),MIB(191),MIB(64),MIB(128))==MIB(11));
    assert(elf_exec_low_capacity(MIB(11),MIB(192),MIB(64),MIB(128))==MIB(128));
    assert(elf_exec_low_capacity(MIB(144),MIB(200),MIB(64),MIB(128))==MIB(136));
    assert(elf_exec_low_capacity(MIB(11),MIB(64),MIB(64),MIB(128))==0);
    assert(elf_exec_low_capacity(MIB(11),MIB(200),MIB(64),MIB(128)+1)==MIB(128)+4096);
    assert(elf_exec_low_capacity(MIB(11),MIB(200),MIB(64),SIZE_MAX)==0);
    puts("ELF_EXEC_LOW_ADMISSION_OK");
    puts("ELF_COW_EXEC_REUSE_CAP_OK");
}
