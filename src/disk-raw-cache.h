/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_DISK_RAW_CACHE_H
#define BASICOS_DISK_RAW_CACHE_H
#include "storage.h"
enum { DISK_RAW_PAGE_SECTORS=8, DISK_RAW_WAYS=4 };
struct disk_raw_page {
    uint64_t page;
    uint32_t age;
    uint8_t valid;
    uint8_t data[DISK_RAW_PAGE_SECTORS*DISK_SECTOR];
};
static inline unsigned disk_raw_set(uint64_t page,unsigned sets){
    return (unsigned)(page^(page>>11)^(page>>22)^(page>>33))&(sets-1);
}
static inline struct disk_raw_page *disk_raw_find(struct disk_raw_page (*cache)[DISK_RAW_WAYS],unsigned sets,uint64_t page){
    struct disk_raw_page *set=cache[disk_raw_set(page,sets)];
    for(unsigned i=0;i<DISK_RAW_WAYS;i++)if(set[i].valid&&set[i].page==page)return &set[i];
    return NULL;
}
static inline bool disk_raw_contains(struct disk_raw_page (*cache)[DISK_RAW_WAYS],unsigned sets,uint64_t lba){
    struct disk_raw_page *p=disk_raw_find(cache,sets,lba/DISK_RAW_PAGE_SECTORS);
    return p&&(p->valid&(1u<<(lba%DISK_RAW_PAGE_SECTORS)));
}
/* Copy a maximal valid run within a cache page, never past a hole. */
static inline unsigned disk_raw_read(struct disk_raw_page (*cache)[DISK_RAW_WAYS],unsigned sets,
                                     uint32_t *clock,uint64_t lba,uint8_t *out,unsigned count){
    struct disk_raw_page *p=disk_raw_find(cache,sets,lba/DISK_RAW_PAGE_SECTORS);
    if(!p)return 0;
    unsigned at=(unsigned)(lba%DISK_RAW_PAGE_SECTORS),n=0;
    while(n<count&&at+n<DISK_RAW_PAGE_SECTORS&&(p->valid&(1u<<(at+n))))++n;
    if(n){memcpy(out,p->data+(size_t)at*DISK_SECTOR,(size_t)n*DISK_SECTOR);p->age=++*clock;}
    return n;
}
static inline void disk_raw_store(struct disk_raw_page (*cache)[DISK_RAW_WAYS],unsigned sets,
                                  uint32_t *clock,uint64_t lba,const uint8_t *data,unsigned count){
    while(count){
        uint64_t page=lba/DISK_RAW_PAGE_SECTORS;
        struct disk_raw_page *p=disk_raw_find(cache,sets,page);
        if(!p){
            struct disk_raw_page *set=cache[disk_raw_set(page,sets)];
            unsigned slot=0;uint32_t oldest=0;
            for(unsigned i=0;i<DISK_RAW_WAYS;i++){
                if(!set[i].valid){slot=i;break;}
                uint32_t age=*clock-set[i].age;if(age>=oldest){oldest=age;slot=i;}
            }
            p=&set[slot];p->page=page;p->valid=0;
        }
        unsigned at=(unsigned)(lba%DISK_RAW_PAGE_SECTORS),n=DISK_RAW_PAGE_SECTORS-at;
        if(n>count)n=count;
        memcpy(p->data+(size_t)at*DISK_SECTOR,data,(size_t)n*DISK_SECTOR);
        p->valid|=(uint8_t)(((1u<<n)-1)<<at);p->age=++*clock;
        data+=(size_t)n*DISK_SECTOR;lba+=n;count-=n;
    }
}
/* Rehash only valid pages into an empty cache. Keep the newest four
 * pages in each destination set, including across clock wraparound. */
static inline void disk_raw_rehash(struct disk_raw_page (*dest)[DISK_RAW_WAYS],unsigned dest_sets,
                                  struct disk_raw_page (*src)[DISK_RAW_WAYS],unsigned src_sets,
                                  uint32_t clock){
    for(unsigned set=0;set<src_sets;set++)for(unsigned way=0;way<DISK_RAW_WAYS;way++){
        const struct disk_raw_page *p=&src[set][way];
        if(!p->valid)continue;
        struct disk_raw_page *target=dest[disk_raw_set(p->page,dest_sets)];
        unsigned victim=0;uint32_t oldest=0;
        for(unsigned i=0;i<DISK_RAW_WAYS;i++){
            if(!target[i].valid){victim=i;break;}
            uint32_t age=clock-target[i].age;
            if(age>=oldest){oldest=age;victim=i;}
        }
        if(target[victim].valid&&clock-p->age>=clock-target[victim].age)continue;
        memcpy(&target[victim],p,sizeof(*p));
    }
}
static inline void disk_raw_invalidate(struct disk_raw_page (*cache)[DISK_RAW_WAYS],unsigned sets,uint64_t lba){
    struct disk_raw_page *p=disk_raw_find(cache,sets,lba/DISK_RAW_PAGE_SECTORS);
    if(p)p->valid&=(uint8_t)~(1u<<(lba%DISK_RAW_PAGE_SECTORS));
}
#endif
