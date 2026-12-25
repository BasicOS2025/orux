/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/disk-raw-cache.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct disk_raw_page cache[8][DISK_RAW_WAYS];
int main(void){
    uint32_t clock=0;uint8_t in[24*DISK_SECTOR],out[24*DISK_SECTOR];
    for(unsigned i=0;i<24;i++)memset(in+(size_t)i*DISK_SECTOR,(int)(i+1),DISK_SECTOR);
    disk_raw_store(cache,8,&clock,3,in,24);
    unsigned off=0;
    while(off<24){
        unsigned n=disk_raw_read(cache,8,&clock,3+off,out+(size_t)off*DISK_SECTOR,24-off);
        assert(n>0);off+=n;
    }
    assert(!memcmp(in,out,sizeof in));
    disk_raw_invalidate(cache,8,9);
    assert(!disk_raw_contains(cache,8,9));
    assert(disk_raw_contains(cache,8,8)&&disk_raw_contains(cache,8,10));
    assert(disk_raw_read(cache,8,&clock,8,out,8)==1&&out[0]==6);
    assert(disk_raw_read(cache,8,&clock,9,out,8)==0);
    memset(in,0xe5,DISK_SECTOR);disk_raw_store(cache,8,&clock,9,in,1);
    assert(disk_raw_read(cache,8,&clock,8,out,8)==8&&out[DISK_SECTOR]==0xe5&&out[2*DISK_SECTOR]==8);
    /* Force five pages into one four-way set, preserving the most recent. */
    uint64_t pages[5];unsigned found=0;
    for(uint64_t page=100;found<5;page++)if(disk_raw_set(page,8)==0)pages[found++]=page;
    for(unsigned i=0;i<5;i++){memset(in,0x31+i,DISK_SECTOR);disk_raw_store(cache,8,&clock,pages[i]*8,in,1);}
    assert(!disk_raw_contains(cache,8,pages[0]*8));
    assert(disk_raw_read(cache,8,&clock,pages[4]*8,out,1)==1&&out[0]==0x35);
    assert(!disk_raw_contains(cache,8,pages[4]*8+1));
    /* Boot cache shrink: collide five pages in the destination while
       retaining them in a larger source; carry validity and exact bytes. */
    static struct disk_raw_page large[32][DISK_RAW_WAYS],small[2][DISK_RAW_WAYS];
    uint64_t shrink_pages[5];found=0;
    for(uint64_t page=1;found<5;page++)if(disk_raw_set(page,2)==0){
        bool unique=true;
        for(unsigned i=0;i<found;i++)if(disk_raw_set(page,32)==disk_raw_set(shrink_pages[i],32))unique=false;
        if(unique)shrink_pages[found++]=page;
    }
    clock=UINT32_MAX-2;
    for(unsigned i=0;i<5;i++){
        memset(in,0x61+i,DISK_SECTOR);
        disk_raw_store(large,32,&clock,shrink_pages[i]*8+3,in,1);
    }
    disk_raw_rehash(small,2,large,32,clock);
    assert(!disk_raw_contains(small,2,shrink_pages[0]*8+3));
    for(unsigned i=1;i<5;i++){
        assert(disk_raw_read(small,2,&clock,shrink_pages[i]*8+3,out,2)==1);
        assert(out[0]==0x61+i&&out[DISK_SECTOR-1]==0x61+i);
        assert(!disk_raw_contains(small,2,shrink_pages[i]*8+4));
    }
    disk_raw_invalidate(small,2,shrink_pages[4]*8+3);
    assert(!disk_raw_contains(small,2,shrink_pages[4]*8+3));
    printf("DISK_RAW_FOLIO_CACHE_OK split runs, invalidation, replacement, LRU, resize and wraparound; page bytes=%zu\n",sizeof(struct disk_raw_page));
    return 0;
}
