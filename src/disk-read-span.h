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
#endif
