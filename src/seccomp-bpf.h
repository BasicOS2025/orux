/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_SECCOMP_BPF_H
#define ORUX_SECCOMP_BPF_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define ORUX_BPF_MAX 4096u
#define ORUX_SECCOMP_FILTERS 4u
#define ORUX_SC_KILL_PROCESS UINT32_C(0x80000000)
#define ORUX_SC_KILL_THREAD UINT32_C(0)
#define ORUX_SC_TRAP UINT32_C(0x00030000)
#define ORUX_SC_ERRNO UINT32_C(0x00050000)
#define ORUX_SC_USER_NOTIF UINT32_C(0x7fc00000)
#define ORUX_SC_TRACE UINT32_C(0x7ff00000)
#define ORUX_SC_LOG UINT32_C(0x7ffc0000)
#define ORUX_SC_ALLOW UINT32_C(0x7fff0000)
#define ORUX_SC_ACTION UINT32_C(0xffff0000)
struct orux_bpf_op {uint16_t code;uint8_t jt,jf;uint32_t k;};
struct orux_seccomp_program {unsigned count; struct orux_bpf_op insn[ORUX_BPF_MAX];};
struct orux_seccomp_chain {unsigned count;struct orux_seccomp_program filter[ORUX_SECCOMP_FILTERS];};
/* Verify every opcode and forward jump. The conservative subset is classic
 * seccomp BPF (not socket/packet loads); no arbitrary kernel memory access. */
static inline bool orux_bpf_validate(const struct orux_seccomp_program *p) {
    unsigned n=p->count;
    if(!n||n>ORUX_BPF_MAX||((p->insn[n-1].code&7)!=6))return false;
    for(unsigned i=0;i<n;i++) {
        struct orux_bpf_op b=p->insn[i]; unsigned c=b.code;
        switch(c) {
        case 0x00: case 0x01: case 0x80: case 0x81: case 0x07: case 0x87:
        case 0x06: case 0x16: break;
        case 0x20: if((b.k&3)||b.k>60)return false; break;
        case 0x60: case 0x61: case 0x02: case 0x03: if(b.k>=16)return false; break;
        case 0x05: if(b.k>=n-i-1)return false; break;
        case 0x15: case 0x1d: case 0x25: case 0x2d: case 0x35: case 0x3d: case 0x45: case 0x4d:
            if(b.jt>=n-i-1||b.jf>=n-i-1)return false;
            break;
        case 0x04: case 0x0c: case 0x14: case 0x1c: case 0x24: case 0x2c:
        case 0x3c: case 0x44: case 0x4c: case 0x54: case 0x5c:
        case 0x6c: case 0x7c: case 0x84: case 0x9c: case 0xa4: case 0xac: break;
        case 0x34: case 0x94: if(!b.k)return false; break;
        case 0x64: case 0x74: if(b.k>=32)return false; break;
        default:return false;
        }
    }
    /* Track definitely initialized scratch cells on every incoming path. */
    uint16_t masks[ORUX_BPF_MAX]={0}; bool reached[ORUX_BPF_MAX]={false};reached[0]=true;
    for(unsigned i=0;i<n;i++){
        if(!reached[i])continue;
        struct orux_bpf_op b=p->insn[i];unsigned c=b.code;uint16_t m=masks[i];
        if((c==0x60||c==0x61)&&!(m&(1u<<b.k)))return false;
        if(c==0x02||c==0x03)m|=(uint16_t)(1u<<b.k);
        if((c&7)==6)continue;
        unsigned targets[2]={i+1,i+1},count=1;
        if(c==0x05)targets[0]=i+1+b.k;
        else if((c&7)==5){targets[0]=i+1+b.jt;targets[1]=i+1+b.jf;count=2;}
        for(unsigned j=0;j<count;j++){
            unsigned t=targets[j];if(t>=n)return false;
            masks[t]=reached[t]?(uint16_t)(masks[t]&m):m;reached[t]=true;
        }
    }return true;
}
static inline uint32_t orux_bpf_eval(const struct orux_seccomp_program *p,const uint32_t data[16]){
    uint32_t a=0,x=0,m[16]={0};
    for(unsigned pc=0;pc<p->count;pc++){
        struct orux_bpf_op b=p->insn[pc];unsigned c=b.code;
        switch(c){
        case 0x00:a=b.k;break;case 0x01:x=b.k;break;
        case 0x20:a=data[b.k/4];break;case 0x60:a=m[b.k];break;case 0x61:x=m[b.k];break;
        case 0x80:a=64;break;case 0x81:x=64;break;case 0x02:m[b.k]=a;break;case 0x03:m[b.k]=x;break;
        case 0x07:x=a;break;case 0x87:a=x;break;
        case 0x06:return b.k;case 0x16:return a;
        case 0x05:pc+=b.k;break;
        default:{
            uint32_t v=(c&8)?x:b.k;
            if((c&7)==5){
                bool pass=false;
                switch(c&0xf0){case 0x10:pass=a==v;break;case 0x20:pass=a>v;break;
                case 0x30:pass=a>=v;break;case 0x40:pass=(a&v)!=0;break;default:return ORUX_SC_KILL_PROCESS;}
                pc+=pass?b.jt:b.jf;
            }else if((c&7)==4){
                switch(c&0xf0){case 0x00:a+=v;break;case 0x10:a-=v;break;case 0x20:a*=v;break;
                case 0x30:if(!v)return ORUX_SC_KILL_PROCESS;a/=v;break;case 0x40:a|=v;break;case 0x50:a&=v;break;
                case 0x60:a=v>=32?0:a<<v;break;case 0x70:a=v>=32?0:a>>v;break;case 0x80:a=0u-a;break;
                case 0x90:if(!v)return ORUX_SC_KILL_PROCESS;a%=v;break;case 0xa0:a^=v;break;
                default:return ORUX_SC_KILL_PROCESS;}
            }else return ORUX_SC_KILL_PROCESS;
        }}
    }return ORUX_SC_KILL_PROCESS;
}
static inline uint32_t orux_seccomp_eval(const struct orux_seccomp_chain *chain,const uint32_t data[16]){
    uint32_t result=ORUX_SC_ALLOW;
    for(unsigned i=chain->count;i>0;i--){
        uint32_t r=orux_bpf_eval(&chain->filter[i-1],data);
        switch(r&ORUX_SC_ACTION){
        case ORUX_SC_KILL_PROCESS:case ORUX_SC_KILL_THREAD:case ORUX_SC_TRAP:case ORUX_SC_ERRNO:
        case ORUX_SC_USER_NOTIF:case ORUX_SC_TRACE:case ORUX_SC_LOG:case ORUX_SC_ALLOW:break;
        default:r=ORUX_SC_KILL_PROCESS;break;
        }
        if((int32_t)(r&ORUX_SC_ACTION)<(int32_t)(result&ORUX_SC_ACTION))result=r;
    }return result;
}
#endif
