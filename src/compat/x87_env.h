/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_X87_ENV_H
#define ORUX_X87_ENV_H
#include <stdint.h>
#define ORUX_X87_ENV32_BYTES 28
static inline unsigned x87_get16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static inline void x87_put16(uint8_t *p,unsigned n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static inline void orux_x87_save32(uint8_t *fx,uint8_t *env) {
    for(unsigned i=0;i<ORUX_X87_ENV32_BYTES;i++)env[i]=0;
    unsigned top=(x87_get16(fx+2)>>11)&7,tags=0;
    for(unsigned physical=0;physical<8;physical++) {
        unsigned tag=3;
        if(fx[4]&(1u<<physical)) {
            const uint8_t *st=fx+32+16*((physical+8-top)&7);
            unsigned exponent=x87_get16(st+8)&0x7fff;
            unsigned nonzero=0;for(unsigned i=0;i<8;i++)nonzero|=st[i];
            tag=!exponent&&!nonzero?1:(!exponent||exponent==0x7fff||!(st[7]&0x80))?2:0;
        }
        tags|=tag<<(physical*2);
    }
    x87_put16(env,x87_get16(fx));x87_put16(env+4,x87_get16(fx+2));x87_put16(env+8,tags);
    for(unsigned i=0;i<4;i++){env[12+i]=fx[8+i];env[20+i]=fx[16+i];}
    x87_put16(env+18,x87_get16(fx+6)&0x7ff);
    /* FNSTENV masks x87 exceptions after saving the original control word. */
    x87_put16(fx,x87_get16(fx)|0x3f);
}
static inline void orux_x87_load32(uint8_t *fx,const uint8_t *env) {
    unsigned oldtop=(x87_get16(fx+2)>>11)&7,newtop=(x87_get16(env+4)>>11)&7;
    if(oldtop!=newtop){
        uint8_t copy[128];
        for(unsigned i=0;i<128;i++)copy[i]=fx[32+i];
        for(unsigned i=0;i<8;i++)for(unsigned j=0;j<16;j++)
            fx[32+16*i+j]=copy[16*((i+newtop+8-oldtop)&7)+j];
    }
    x87_put16(fx,x87_get16(env));x87_put16(fx+2,x87_get16(env+4));
    unsigned tags=x87_get16(env+8);
    fx[4]=0;for(unsigned i=0;i<8;i++)if(((tags>>(2*i))&3)!=3)fx[4]|=(uint8_t)(1u<<i);
    x87_put16(fx+6,x87_get16(env+18)&0x7ff);
    for(unsigned i=0;i<8;i++){fx[8+i]=i<4?env[12+i]:0;fx[16+i]=i<4?env[20+i]:0;}
}
#endif
