#include "../src/compat/x87_float.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    const uint64_t exact[]={0,UINT64_C(0x8000000000000000),UINT64_C(0x3ff8000000000000),
        UINT64_C(0xc004000000000000),1,UINT64_C(0x000fffffffffffff),
        UINT64_C(0x0010000000000000),UINT64_C(0x7fefffffffffffff),
        UINT64_C(0x7ff0000000000000),UINT64_C(0xfff0000000000000),
        UINT64_C(0x7ff8123456789abc)};
    for(unsigned i=0;i<sizeof(exact)/sizeof(*exact);i++){
        unsigned ex=0;
        struct orux_x87_float v=orux_x87_from_f64(exact[i],&ex);
        unsigned out_ex=0;
        assert(orux_x87_to_f64(v,0,&out_ex)==exact[i]);
        assert(out_ex==0);
    }
    unsigned ex=0;
    struct orux_x87_float v={UINT64_C(0x8000000000000400),16383};
    assert(orux_x87_to_f64(v,0,&ex)==UINT64_C(0x3ff0000000000000)&&ex==ORUX_X87_PE);
    ex=0;assert(orux_x87_to_f64(v,2,&ex)==UINT64_C(0x3ff0000000000001));
    v.exponent|=32768;ex=0;
    assert(orux_x87_to_f64(v,1,&ex)==UINT64_C(0xbff0000000000001));
    v=(struct orux_x87_float){UINT64_C(0x8000000000000000),16383-1075};ex=0;
    assert(orux_x87_to_f64(v,0,&ex)==0&&ex==(ORUX_X87_UE|ORUX_X87_PE));
    ex=0;assert(orux_x87_to_f64(v,2,&ex)==1);
    v=(struct orux_x87_float){UINT64_C(0x8000000000000000),16383+1024};ex=0;
    assert(orux_x87_to_f64(v,0,&ex)==UINT64_C(0x7ff0000000000000)&&ex==(ORUX_X87_OE|ORUX_X87_PE));
    ex=0;assert(orux_x87_to_f64(v,3,&ex)==UINT64_C(0x7fefffffffffffff));
    ex=0;v=orux_x87_from_f64(UINT64_C(0x7ff0000000000001),&ex);
    assert(ex==ORUX_X87_IE);
    ex=0;assert(orux_x87_to_f64(v,0,&ex)==UINT64_C(0x7ff8000000000001));
    puts("X87_FLOAT64_OK");
}
