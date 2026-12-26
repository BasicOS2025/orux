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
    /* V156 local launch had 2753 MiB low and 20 MiB high free. */
    assert(elf_browser_start_budget(1,MIB(2753),MIB(20))==MIB(1152));
    assert(elf_browser_start_budget(1,MIB(3000),MIB(72))==MIB(1472));
    assert(elf_browser_start_budget(1,MIB(3072),0)==MIB(1472));
    assert(elf_browser_start_budget(1,MIB(2753),SIZE_MAX)==MIB(1472));
    assert(elf_browser_start_budget(0,MIB(2753),MIB(20))==MIB(1536));
    size_t returned=MIB(1472)-elf_browser_start_budget(1,MIB(2753),MIB(20));
    assert(returned==MIB(320));
    assert(MIB(108)-MIB(64)<MIB(81));
    assert(MIB(108)+returned-MIB(64)>=MIB(81));
    /* Actual V160 failed the next isolated renderer at 84 MiB free;
       preserve the 64 MiB root floor and the normal 81 MiB snapshot. */
    size_t extra=MIB(1408)-elf_browser_start_budget(1,MIB(2753),MIB(20));
    assert(extra==MIB(256));
    assert(MIB(84)-MIB(64)<MIB(81));
    assert(MIB(84)+extra-MIB(64)>=MIB(81));
    size_t spare=MIB(1344)-elf_browser_start_budget(1,MIB(2753),MIB(20));
    assert(spare==MIB(192));
    assert(MIB(66)+spare-MIB(64)>=2*MIB(81));
    puts("ELF_CONSTRAINED_BROWSER_BUDGET_OK");
    puts("ELF_EXEC_LOW_ADMISSION_OK");
    puts("ELF_COW_EXEC_REUSE_CAP_OK");
}
