#include "../src/ramzip.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void) {
    uint8_t a[RAMZIP_PAGE*2],b[RAMZIP_PAGE*2];
    unsigned pages,bytes;
    memset(a,0x55,sizeof a); memset(b,0,sizeof b);
    assert(ramzip_selftest());
    assert(ramzip_read(0,b,sizeof b)==sizeof b);
    for(size_t i=0;i<sizeof b;i++) assert(b[i]==0);
    assert(ramzip_write(3,a,sizeof a)==sizeof a);
    assert(ramzip_read(3,b,sizeof b)==sizeof b&&!memcmp(a,b,sizeof a));
    ramzip_info(&pages,&bytes);
    assert(pages==3&&bytes<512);
    for(size_t i=0;i<RAMZIP_PAGE;i++) a[i]=(uint8_t)(i*29+i/256);
    assert(ramzip_write(RAMZIP_PAGE,a,RAMZIP_PAGE)==RAMZIP_PAGE);
    assert(ramzip_read(RAMZIP_PAGE,b,RAMZIP_PAGE)==RAMZIP_PAGE&&!memcmp(a,b,RAMZIP_PAGE));
    memset(a,0,sizeof a);
    assert(ramzip_write(0,a,sizeof a)==sizeof a);
    ramzip_info(&pages,&bytes); assert(pages==1&&bytes<512);
    assert(ramzip_write(RAMZIP_SIZE-4,b,8)==4);
    assert(ramzip_read(RAMZIP_SIZE-4,a,8)==4&&!memcmp(a,b,4));
    puts("RAMZIP_OK");
}
