#include "../src/compat/futex_op.h"
#include <assert.h>
#include <stdio.h>
#define ENCODE(op,arg,cmp,carg) ((uint32_t)(op)<<28|((uint32_t)(cmp)<<24)|(((uint32_t)(arg)&4095)<<12)|((uint32_t)(carg)&4095))
int main(void){
    uint32_t n=0;bool hit=false;
    assert(!orux_futex_op(ENCODE(1,1,0,5),5,&n,&hit)&&n==6&&hit);
    assert(!orux_futex_op(ENCODE(0,-1,2,0),UINT32_MAX,&n,&hit)&&n==UINT32_MAX&&hit);
    assert(!orux_futex_op(ENCODE(8|2,3,1,1),1,&n,&hit)&&n==9&&!hit);
    assert(orux_futex_op(ENCODE(8|1,32,0,0),0,&n,&hit)==-22);
    assert(orux_futex_op(ENCODE(7,0,0,0),0,&n,&hit)==-38);
    puts("FUTEX_WAKE_OP_OK");
}
