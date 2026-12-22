#include "../src/compat/x87_env.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    uint8_t fx[160]={0},env[28];
    x87_put16(fx,0x0340);x87_put16(fx+2,3u<<11);
    fx[4]=1u<<3;fx[32+7]=0x80;fx[32+8]=0xff;fx[32+9]=0x3f;
    orux_x87_save32(fx,env);
    assert(x87_get16(env)==0x0340&&x87_get16(env+4)==3u<<11);
    assert(((x87_get16(env+8)>>6)&3)==0&&x87_get16(fx)==0x037f);
    orux_x87_load32(fx,env);
    assert(x87_get16(fx)==0x0340&&fx[4]==(1u<<3));
    puts("X87_ENV_OK");
}
