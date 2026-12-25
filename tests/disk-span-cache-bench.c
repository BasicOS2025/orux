/* SPDX-License-Identifier: GPL-2.0-only */
/* Host microbenchmark: real disk cache metadata, not controller or boot timing. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include <assert.h>
#include "disk.c"
static bool old_contains(uint64_t lba){
    if(disk_raw_contains(raw_cache,raw_cache_sets,lba))return true;
    unsigned first=sector_set(lba,COMPRESSED_CACHE_SLOTS/CACHE_WAYS)*CACHE_WAYS;
    for(unsigned i=first;i<first+CACHE_WAYS;i++)if(compressed_cache[i].valid&&compressed_cache[i].lba==lba)return true;
    return false;
}
static uint64_t ts(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;}
int main(void){
    static uint8_t bytes[4096];
    uint64_t total[2]={0};
    volatile unsigned sink=0;
    for(unsigned mode=0;mode<4;mode++){
        memset(raw_cache,0,raw_cache_bytes(raw_cache_sets));
        memset(compressed_cache,0,sizeof compressed_cache);
        if(mode)for(unsigned i=8;i<8192;i+=mode==1?16:mode==2?80:128){
            disk_raw_store(raw_cache,raw_cache_sets,&compressed_clock,1000+i,bytes,mode==3?8:1);
            unsigned k=sector_set(1000+i+2,COMPRESSED_CACHE_SLOTS/CACHE_WAYS)*CACHE_WAYS;
            compressed_cache[k].valid=true;compressed_cache[k].lba=1000+i+2;
        }
        for(unsigned x=0;x<128;x++){
            unsigned a,b,n,m; uint64_t lba=1000+x;
            if(old_contains(lba))continue;
            n=disk_read_span(lba,8192-x,old_contains,&a);
            m=disk_read_span_mask(lba,8192-x,cache_mask,&b);
            assert(n==m&&a==b);
        }
        for(unsigned trial=0;trial<6;trial++){
            unsigned method=trial%2;
            uint64_t start=ts();
            for(unsigned i=0;i<1200;i++){
                unsigned first=0;uint64_t lba=1000+(i%8);
                sink+=method?disk_read_span_mask(lba,4096,cache_mask,&first):disk_read_span(lba,4096,old_contains,&first);
            }
            uint64_t elapsed=ts()-start;
            total[method]+=elapsed;
            printf("mode=%u method=%u ms=%.3f\n",mode,method,elapsed/1e6);
        }
    }
    printf("total old=%.3f new=%.3f checksum=%u\n",total[0]/1e6,total[1]/1e6,sink);
}
