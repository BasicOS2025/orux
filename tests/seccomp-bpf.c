/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/seccomp-bpf.h"
#include <assert.h>
#include <stdio.h>
static struct orux_seccomp_chain chain;
int main(void){
    struct orux_seccomp_program *p=&chain.filter[0];p->count=4;
    p->insn[0]=(struct orux_bpf_op){0x20,0,0,0};
    p->insn[1]=(struct orux_bpf_op){0x15,0,1,39};
    p->insn[2]=(struct orux_bpf_op){6,0,0,ORUX_SC_ERRNO|1};
    p->insn[3]=(struct orux_bpf_op){6,0,0,ORUX_SC_ALLOW};
    assert(orux_bpf_validate(p));chain.count=1;uint32_t data[16]={39};
    assert(orux_seccomp_eval(&chain,data)==(ORUX_SC_ERRNO|1));
    data[0]=102;assert(orux_seccomp_eval(&chain,data)==ORUX_SC_ALLOW);
    p->insn[1].jf=255;assert(!orux_bpf_validate(p));p->insn[1].jf=1;
    p->insn[0]=(struct orux_bpf_op){0x60,0,0,0};assert(!orux_bpf_validate(p));
    puts("SECCOMP_BPF_OK");
}
