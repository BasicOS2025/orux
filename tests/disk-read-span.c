/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/disk-read-span.h"
static bool hit[DISK_READ_SPAN_MAX+16];
static uint64_t base=100;
static bool contains(uint64_t lba){return lba>=base&&lba-base<sizeof hit&&hit[lba-base];}
static uint8_t mask(uint64_t lba){
    uint8_t result=0;
    for(unsigned i=0;i<8;i++)if(contains(lba+i))result|=(uint8_t)(1u<<i);
    return result;
}
static uint32_t rng=0x12345678;
static uint32_t random32(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void compare(unsigned limit){
    unsigned a=0,b=0;
    unsigned x=disk_read_span(base,limit,contains,&a);
    unsigned y=disk_read_span_mask(base,limit,mask,&b);
    assert(x==y&&a==b);
}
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
    for(unsigned trial=0;trial<10000;trial++){
        base=100+(random32()&7);
        unsigned limit=1+random32()%DISK_READ_SPAN_MAX,mode=trial%5,run=1;
        bool state=false;
        for(unsigned i=0;i<limit;i++){
            if(!--run){run=1+random32()%(mode==0?2:mode==1?8:mode==2?64:mode==3?256:8192);state=!state;}
            hit[i]=state;
        }
        hit[0]=false;
        compare(limit);
    }
    puts("DISK_READ_SPAN_MASK_EQUIVALENT_OK 10000");
    puts("DISK_READ_SPAN_COALESCE_OK");
    return 0;
}
