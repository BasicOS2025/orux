#include "../src/compat/x87_arith.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

int main(void){
#ifdef __x86_64__
    long double lhs=6,rhs=2,out=0;
    const long double expected[]={8,12,6,6,4,-4,3,1.0L/3.0L};
    for(unsigned op=0;op<8;op++){
        uint16_t status=0;
        struct orux_x87_raw a,b,r;
        memcpy(a.bytes,&lhs,10);memcpy(b.bytes,&rhs,10);
        assert(orux_x87_arithmetic(a.bytes,b.bytes,op,0x037f,r.bytes,&status));
        memcpy(&out,r.bytes,10);
        assert(out==expected[op]);
        if(op==2||op==3)assert(!(status&0x4500));
    }
    uint16_t status=0;struct orux_x87_raw a,b,r;
    lhs=2;rhs=6;memcpy(a.bytes,&lhs,10);memcpy(b.bytes,&rhs,10);
    assert(orux_x87_arithmetic(a.bytes,b.bytes,2,0x037f,r.bytes,&status));
    assert((status&0x4500)==0x0100);
    lhs=rhs;memcpy(a.bytes,&lhs,10);
    assert(orux_x87_arithmetic(a.bytes,b.bytes,2,0x037f,r.bytes,&status));
    assert((status&0x4500)==0x4000);
    lhs=17;rhs=5;memcpy(a.bytes,&lhs,10);memcpy(b.bytes,&rhs,10);
    assert(orux_x87_arithmetic(a.bytes,b.bytes,8,0x037f,r.bytes,&status));
    memcpy(&out,r.bytes,10);assert(out==2 && (status&0x4700)==0x4200);
    lhs=18;memcpy(a.bytes,&lhs,10);
    assert(orux_x87_arithmetic(a.bytes,b.bytes,9,0x037f,r.bytes,&status));
    memcpy(&out,r.bytes,10);assert(out==-2 && (status&0x4700)==0x0100);
    lhs=0x1p300L;rhs=3;memcpy(a.bytes,&lhs,10);memcpy(b.bytes,&rhs,10);
    unsigned passes=0;
    do{
        assert(orux_x87_arithmetic(a.bytes,b.bytes,8,0x037f,r.bytes,&status));
        memcpy(a.bytes,r.bytes,10);
        assert(++passes<20);
    }while(status&0x0400);
    memcpy(&out,r.bytes,10);assert(passes>1 && out==1);
    lhs=1;rhs=0;memcpy(a.bytes,&lhs,10);memcpy(b.bytes,&rhs,10);
    assert(orux_x87_arithmetic(a.bytes,b.bytes,6,0x037f,r.bytes,&status));
    assert(status&4);
#endif
    puts("X87_ARITH_OK");
}
