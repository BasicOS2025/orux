/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_VA_RANGE_H
#define ORUX_VA_RANGE_H
#include <stdint.h>
#include <stddef.h>
struct orux_va_range { uint64_t start,end; };
/* Search unsorted reserved ranges, wrapping instead of reporting ENOMEM
 * solely because a high explicit hint advanced the allocation cursor. */
static inline uint64_t orux_va_gap(const struct orux_va_range *ranges,size_t count,
                                   uint64_t start,uint64_t size,uint64_t minimum,uint64_t limit) {
    if (!size||size>limit-minimum) return 0;
    if(start<minimum||start>=limit||size>limit-start) start=minimum;
    uint64_t original=start;
    for(unsigned pass=0;pass<2;pass++) {
        for(size_t i=0;i<count;) {
            if(start>=limit||size>limit-start) break;
            if(start<ranges[i].end&&ranges[i].start<start+size) {
                start=ranges[i].end;i=0;
            } else ++i;
            if(i==count&&start<limit&&size<=limit-start)return start;
        }
        if(!count&&start<limit&&size<=limit-start)return start;
        if(original==minimum)break;
        start=minimum;
    }
    return 0;
}
#endif
