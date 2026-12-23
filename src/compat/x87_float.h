/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_X87_FLOAT_H
#define ORUX_X87_FLOAT_H
#include <stdint.h>
#include <stdbool.h>

enum { ORUX_X87_IE=1, ORUX_X87_DE=2, ORUX_X87_OE=8,
       ORUX_X87_UE=16, ORUX_X87_PE=32 };
struct orux_x87_float { uint64_t mantissa; uint16_t exponent; };

/* Convert memory IEEE binary64 to the architectural 80-bit representation
 * of the x87 register. The load is exact except quieting a masked SNaN. */
static inline struct orux_x87_float orux_x87_from_f64(uint64_t bits,unsigned *exceptions){
    uint64_t m=bits&UINT64_C(0x000fffffffffffff);
    unsigned e=(unsigned)((bits>>52)&2047u),sign=(unsigned)(bits>>48)&32768u;
    int exponent=0;
    if(e){
        exponent=e==2047?32767:(int)e+16383-1023;
        if(e==2047&&m&&!(m&UINT64_C(0x8000000000000))){
            *exceptions|=ORUX_X87_IE;m|=UINT64_C(0x8000000000000);
        }
        m|=UINT64_C(1)<<52;
    }else if(m){
        *exceptions|=ORUX_X87_DE;
        exponent=16383-1022;
        while(!(m&(UINT64_C(1)<<52))){m<<=1;--exponent;}
    }
    return (struct orux_x87_float){m<<11,(uint16_t)(exponent|sign)};
}
static inline uint64_t orux_x87_round_shift(uint64_t m,unsigned shift,unsigned round,bool negative,bool *inexact){
    if(!shift){*inexact=false;return m;}
    uint64_t value=shift<64?m>>shift:0;
    uint64_t discarded=shift<64?m&((UINT64_C(1)<<shift)-1):m;
    *inexact=discarded!=0;
    if(!discarded)return value;
    if(!round){
        if(shift<64){
            uint64_t half=UINT64_C(1)<<(shift-1);
            if(discarded>half||(discarded==half&&(value&1)))++value;
        }else if(shift==64&&discarded>(UINT64_C(1)<<63))++value;
    }else if((round==1&&negative)||(round==2&&!negative))++value;
    return value;
}
static inline uint64_t orux_x87_overflow64(uint64_t sign,unsigned round,unsigned *exceptions){
    *exceptions|=ORUX_X87_OE|ORUX_X87_PE;
    bool negative=sign!=0;
    return sign|((!round||(round==1&&negative)||(round==2&&!negative))?
                 UINT64_C(0x7ff0000000000000):UINT64_C(0x7fefffffffffffff));
}
/* Narrow an extended value using the guest's RC rounding control. */
static inline uint64_t orux_x87_to_f64(struct orux_x87_float v,unsigned round,unsigned *exceptions){
    uint64_t sign=(uint64_t)(v.exponent&32768u)<<48,m=v.mantissa;
    unsigned e=v.exponent&32767u;
    if(!e&&!m)return sign;
    if(e==32767){
        if(!(m&(UINT64_C(1)<<63))){*exceptions|=ORUX_X87_IE;return UINT64_C(0xfff8000000000000);}
        uint64_t fraction=(m>>11)&UINT64_C(0x000fffffffffffff);
        if(m&(UINT64_C(0x7fffffffffffffff))){
            if(!(m&(UINT64_C(1)<<62)))*exceptions|=ORUX_X87_IE;
            fraction|=UINT64_C(0x0008000000000000);
        }
        return sign|UINT64_C(0x7ff0000000000000)|fraction;
    }
    if(e&&!(m&(UINT64_C(1)<<63))){*exceptions|=ORUX_X87_IE;return UINT64_C(0xfff8000000000000);}
    int exponent=(e?(int)e:1)-16383;
    if(exponent>1023)return orux_x87_overflow64(sign,round,exceptions);
    bool inexact=false;
    if(exponent>=-1022){
        uint64_t rounded=orux_x87_round_shift(m,11,round,sign!=0,&inexact);
        if(inexact)*exceptions|=ORUX_X87_PE;
        if(rounded==(UINT64_C(1)<<53)){rounded>>=1;++exponent;}
        if(exponent>1023)return orux_x87_overflow64(sign,round,exceptions);
        return sign|((uint64_t)(exponent+1023)<<52)|(rounded&UINT64_C(0x000fffffffffffff));
    }
    unsigned shift=(unsigned)(11-1022-exponent);
    uint64_t rounded=orux_x87_round_shift(m,shift,round,sign!=0,&inexact);
    if(inexact)*exceptions|=ORUX_X87_UE|ORUX_X87_PE;
    return sign|rounded;
}
#endif
