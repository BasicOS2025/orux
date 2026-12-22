/* SPDX-License-Identifier: GPL-2.0-only */
#include "win_map.h"
#include <assert.h>
#include <string.h>

static uint8_t arena[1024*1024],info[48];
static uint8_t *output(void *ctx,uint64_t addr,size_t bytes) {
    (void)ctx;
    return addr==1&&bytes<=sizeof(info)?info:NULL;
}
int main(void) {
    for (unsigned word=4;word<=8;word+=4) {
        size_t used=4096;
        struct win_guest g={.word=word,.memory=output};
        win_map_reset(arena,sizeof(arena),&used,0x400000,word==8);
        uint32_t error=0;
#define CALL(op,...) win_virtual(op,&g,(uint64_t[4]){__VA_ARGS__},&error)
        uint64_t base=CALL(VM_ALLOC,0,8192,0x2000,4);
        assert(base&&!(base%65536));
        assert(!win_map_memory(base,1,false,NULL));
        assert(CALL(VM_ALLOC,base,4096,0x1000,4)==base);
        assert(!win_map_memory(base+4095,2,false,NULL));
        uint8_t *p=win_map_memory(base,1,true,NULL);
        assert(p&&!*p);
        *p=42;
        assert(CALL(VM_PROTECT,base,1,32,1)&&info[0]==4);
        assert(!win_map_memory(base,1,true,NULL)&&win_virtual_code(base,1));
        assert(!win_virtual_code(base+4095,2));
        assert(CALL(VM_QUERY,base,1,48)==(word==8?48:28));
        assert(info[3*word+1]==16&&info[4*word+4]==32);
        assert(CALL(VM_FREE,base,4096,0x4000));
        assert(!win_virtual_code(base,1));
        assert(CALL(VM_ALLOC,base,4096,0x1000,4)==base&&!*p);
        *p=1;
        assert(CALL(VM_DISCARD,base,4096)&&!*p&&!error);
        assert(CALL(VM_FREE,base,0,0x8000));
        assert(!win_map_memory(base,1,false,NULL));
    }
}
