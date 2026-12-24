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
    puts("ELF_COW_EXEC_REUSE_CAP_OK");
}
