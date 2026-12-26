/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include "disk.c"
enum { N=4096, BASE=1003 };
static uint8_t a[N*SECTOR],b[N*SECTOR],bits_a[(N+7)/8],bits_b[(N+7)/8],pages[8*SECTOR];
static void old_overlay(uint64_t lba,uint8_t *out,unsigned count,uint8_t *bits){
    uint8_t sector[SECTOR];
    for(unsigned i=0;i<count;i++)if(cached_sector(lba+i,sector)){
        memcpy(out+(size_t)i*SECTOR,sector,SECTOR);bits[i>>3]|=(uint8_t)(1u<<(i&7));
    }
}
static uint64_t ts(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;}
int main(void){
    volatile unsigned sink=0;uint64_t total[2]={0};
    for(unsigned mode=0;mode<4;mode++){
        memset(raw_cache,0,raw_cache_bytes(raw_cache_sets));memset(compressed_cache,0,sizeof compressed_cache);
        compressed_clock=0;memset(&compressed_codec,0,sizeof compressed_codec);
        for(unsigned i=0;i<N;i++){
            unsigned r=(i*37u+13u)%97;
            if((mode==0&&i%32==0)||(mode==1&&i%16<8)||(mode==2&&r<25)||(mode==3&&i%9<7)){
                memset(pages,(int)(i%251),SECTOR);
                raw_cache_store(BASE+i,pages);
            }else if(i%31==4){
                memset(pages,(int)(1+i%19),SECTOR);cache_sector(BASE+i,pages);
            }
        }
        memset(a,0xa5,sizeof a);memcpy(b,a,sizeof a);memset(bits_a,0,sizeof bits_a);memset(bits_b,0,sizeof bits_b);
        boot_disk_metrics.raw_hits=boot_disk_metrics.packed_hits=0;
        old_overlay(BASE,a,N,bits_a);
        uint32_t rh=boot_disk_metrics.raw_hits,ph=boot_disk_metrics.packed_hits;
        boot_disk_metrics.raw_hits=boot_disk_metrics.packed_hits=0;
        overlay_cached_range(BASE,b,N,bits_b);
        assert(!memcmp(a,b,sizeof a)&&!memcmp(bits_a,bits_b,sizeof bits_a));
        assert(rh==boot_disk_metrics.raw_hits&&ph==boot_disk_metrics.packed_hits);
        printf("mode %u raw %u packed %u exact\n",mode,rh,ph);
        for(unsigned trial=0;trial<6;trial++){
            unsigned method=trial&1;uint64_t start=ts();
            for(unsigned i=0;i<120;i++){
                memset(bits_b,0,sizeof bits_b);
                if(method)overlay_cached_range(BASE,b,N,bits_b);else old_overlay(BASE,b,N,bits_b);
                sink+=b[(i*711u)%(N*SECTOR)]+bits_b[i%sizeof bits_b];
            }
            uint64_t elapsed=ts()-start;total[method]+=elapsed;
            printf("mode %u method %u %.3f ms\n",mode,method,elapsed/1e6);
        }
    }
    printf("DISK_OVERLAY_OK total old %.3f ms new %.3f ms sink %u\n",total[0]/1e6,total[1]/1e6,sink);
}
