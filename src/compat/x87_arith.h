/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_X87_ARITH_H
#define ORUX_X87_ARITH_H
#include <stdint.h>
#include <stdbool.h>

/* A fixed set of real x87 operations on two validated 80-bit operands.
 * Preserve the supervisor FPU/XMM state. Guest exception masks are
 * applied by the interpreter after this isolated hardware calculation. */
#ifdef __x86_64__
struct orux_x87_raw { uint8_t bytes[10]; };
static inline bool orux_x87_arithmetic(const uint8_t *lhs,const uint8_t *rhs,
                                       unsigned operation,uint16_t guest_control,
                                       uint8_t *out,uint16_t *status){
    uint8_t saved[512] __attribute__((aligned(16)));
    struct orux_x87_raw a,b,result;
    for(unsigned i=0;i<10;i++){a.bytes[i]=lhs[i];b.bytes[i]=rhs[i];}
    uint16_t control=(uint16_t)(guest_control|0x3f),sw;
    __asm__ volatile("fxsave %0\n\tfninit\n\tfldcw %1\n\tfldt %2\n\tfldt %3"
                     : "=m"(saved):"m"(control),"m"(b),"m"(a):"memory");
    bool okay=true;
    switch(operation){
    case 0:__asm__ volatile("fadd %%st(1),%%st":::"memory");break;
    case 1:__asm__ volatile("fmul %%st(1),%%st":::"memory");break;
    case 2:case 3:__asm__ volatile("fcom %%st(1)":::"memory");break;
    case 4:__asm__ volatile("fsub %%st(1),%%st":::"memory");break;
    case 5:__asm__ volatile("fsubr %%st(1),%%st":::"memory");break;
    case 6:__asm__ volatile("fdiv %%st(1),%%st":::"memory");break;
    case 7:__asm__ volatile("fdivr %%st(1),%%st":::"memory");break;
    case 8:__asm__ volatile("fprem":::"memory");break;
    case 9:__asm__ volatile("fprem1":::"memory");break;
    default:okay=false;break;
    }
    __asm__ volatile("fnstsw %0\n\tfstpt %1\n\tfxrstor %2"
                     :"=m"(sw),"=m"(result):"m"(saved):"memory");
    if(!okay)return false;
    *status=sw;
    for(unsigned i=0;i<10;i++)out[i]=result.bytes[i];
    return true;
}
#endif
#endif
