/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_DISK_READ_SPAN_H
#define BASICOS_DISK_READ_SPAN_H
#include <stdbool.h>
#include <stdint.h>
enum { DISK_READ_SPAN_MAX=8192, DISK_READ_SPAN_GAP=64 };
/* The first sector is a cache miss. Bridge only short cached islands,
   end at a miss, and retain the original first contiguous miss span. */
static inline unsigned disk_read_span(uint64_t lba,unsigned limit,
                                      bool (*contains)(uint64_t),unsigned *first){
    unsigned end=1,gap=0;
    *first=limit;
    for(unsigned i=1;i<limit;++i){
        if(contains(lba+i)){
            if(*first==limit)*first=i;
            if(++gap>=DISK_READ_SPAN_GAP)break;
        }else{end=i+1;gap=0;}
    }
    return end;
}
/* Query each aligned eight-sector folio once. Raw cache metadata is
   page-granular; the caller supplies a bit for each present sector. */
static inline unsigned disk_read_span_mask(uint64_t lba,unsigned limit,
                                           uint8_t (*mask)(uint64_t),unsigned *first){
    unsigned end=1,gap=0,i=1;
    *first=limit;
    while(i<limit){
        uint64_t sector=lba+i;
        unsigned offset=(unsigned)(sector&7u),n=8u-offset;
        if(n>limit-i)n=limit-i;
        unsigned bits=(mask(sector-offset)>>offset)&((1u<<n)-1);
        if(!bits){end=i+n;gap=0;i+=n;continue;}
        if(bits==((1u<<n)-1)){
            if(*first==limit)*first=i;
            if(gap+n>=DISK_READ_SPAN_GAP)break;
            gap+=n;i+=n;continue;
        }
        for(unsigned j=0;j<n;j++){
            if(bits&(1u<<j)){
                if(*first==limit)*first=i+j;
                if(++gap>=DISK_READ_SPAN_GAP)return end;
            }else{end=i+j+1;gap=0;}
        }
        i+=n;
    }
    return end;
}
#endif
