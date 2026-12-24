/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/disk-read-span.h"
static bool hit[DISK_READ_SPAN_MAX];
static bool contains(uint64_t lba){return hit[lba-100];}
int main(void){
    unsigned first=0;
    assert(disk_read_span(100,1,contains,&first)==1&&first==1);
    assert(disk_read_span(100,8192,contains,&first)==8192&&first==8192);
    for(unsigned i=1;i<8192;i+=2)hit[i]=true;
    assert(disk_read_span(100,8192,contains,&first)==8191&&first==1);
    memset(hit,0,sizeof hit);for(unsigned i=4;i<68;++i)hit[i]=true;
    assert(disk_read_span(100,200,contains,&first)==4&&first==4);
    hit[67]=false;
    assert(disk_read_span(100,200,contains,&first)==200&&first==4);
    memset(hit,1,sizeof hit);hit[0]=false;
    assert(disk_read_span(100,8192,contains,&first)==1&&first==1);
    puts("DISK_READ_SPAN_COALESCE_OK");
    return 0;
}
