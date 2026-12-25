/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual exFAT image fixture; FAT changes exist only in a read overlay. */
#include "../src/exfat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
enum { CLUSTER=8192, CLUSTERS=1024, RUN=256, SIZE=CLUSTER*CLUSTERS };
static FILE *disk;
static uint64_t fat, heap;
static uint32_t base;
static unsigned reads,bulk_calls,bulk_sectors,largest;
static bool overlay,broken;
static uint64_t fail_sector=UINT64_MAX;
static void put32(uint8_t *p,uint32_t n){p[0]=n;p[1]=n>>8;p[2]=n>>16;p[3]=n>>24;}
static bool raw(uint64_t lba,uint8_t *out,unsigned n){
    if(lba<=fail_sector&&fail_sector-lba<n)return false;
    return fseek(disk,(long)(lba*512),SEEK_SET)==0&&fread(out,512,n,disk)==n;
}
static bool rd(uint64_t lba,uint8_t *out){
    ++reads;if(!raw(lba,out,1))return false;
    if(overlay){
        const unsigned from[]={RUN-1,3*RUN-1,2*RUN-1,CLUSTERS-1};
        const uint32_t to[]={base+2*RUN,base+RUN,base+3*RUN,UINT32_MAX};
        for(unsigned i=0;i<4;i++){
            uint32_t c=base+from[i];
            if(lba==fat+c/128)put32(out+(c%128)*4,broken&&i==0?UINT32_MAX:to[i]);
        }
    }
    return true;
}
static bool wr(uint64_t lba,const uint8_t *p){(void)lba;(void)p;return false;}
static bool bulk(uint64_t lba,uint8_t *out,unsigned n){
    assert(n&&n<=8192);++bulk_calls;bulk_sectors+=n;if(n>largest)largest=n;
    return raw(lba,out,n);
}
static void mount(struct exfat_node *file){
    uint8_t m[512],b[512];assert(rd(0,m));uint32_t start=le32(m+446+16+8),length=le32(m+446+16+12);
    assert(rd(start,b));fat=start+le32(b+80);heap=start+le32(b+88);
    struct exfat_node apps;assert(exfat_mount(start,length,rd,wr,&apps));
    assert(exfat_find(&apps,"fixture.bin",file));assert(file->contiguous&&file->length==SIZE);base=file->cluster;
}
static double elapsed(struct timespec a,struct timespec b){return (b.tv_sec-a.tv_sec)*1000.0+(b.tv_nsec-a.tv_nsec)/1000000.0;}
int main(int argc,char **argv){
    assert(argc>=2);disk=fopen(argv[1],"rb");assert(disk);
    struct exfat_node file;mount(&file);
    uint8_t *normal=malloc(SIZE),*expected=malloc(SIZE),*actual=malloc(SIZE),*ref=malloc(SIZE);
    assert(normal&&expected&&actual&&ref);
    assert(exfat_read(&file,0,normal,SIZE));
    exfat_set_bulk_reader(bulk);assert(exfat_read(&file,0,actual,SIZE));assert(!memcmp(normal,actual,SIZE));
    for(unsigned i=0;i<160;i++){
        size_t off=(i*63487u)%SIZE,n=1+(i*8191u)%(128*1024);
        if(n>SIZE-off)n=SIZE-off;
        struct exfat_node node=file;if(i%9==0)node.valid=off+n/2;
        assert(exfat_read(&node,off,actual,n));
        size_t initialized=n;if(node.valid<off+n)initialized=node.valid>off?node.valid-off:0;
        assert(!memcmp(actual,normal+off,initialized));for(size_t j=initialized;j<n;j++)assert(actual[j]==0);
    }
    exfat_set_bulk_reader(NULL);
    const unsigned runs[]={0,2,1,3};
    for(unsigned i=0;i<4;i++)memcpy(expected+i*RUN*CLUSTER,normal+runs[i]*RUN*CLUSTER,RUN*CLUSTER);
    overlay=true;file.contiguous=false;
    /* Check true data order and compare the same disk without/with bulk. */
    reads=bulk_calls=bulk_sectors=largest=0;assert(exfat_read(&file,0,ref,SIZE));assert(!memcmp(ref,expected,SIZE));
    unsigned old=reads;reads=0;exfat_set_bulk_reader(bulk);
    struct timespec a,b;timespec_get(&a,TIME_UTC);
    assert(exfat_read(&file,0,actual,SIZE));timespec_get(&b,TIME_UTC);assert(!memcmp(actual,expected,SIZE));
    printf("EXFAT_FRAGMENT_FULL old_single=%u new_single=%u bulk=%u sectors=%u largest=%u ms=%.3f\n",old,reads,bulk_calls,bulk_sectors,largest,elapsed(a,b));
    if(argc>2)assert(bulk_calls==4&&largest==4096&&bulk_sectors==SIZE/512&&reads<100);
    /* Real file ranges, including unaligned first/last sectors, cross-run
       boundaries and explicit uninitialized tails. */
    uint32_t seed=0xf17e;
    for(unsigned i=0;i<300;i++){
        seed=seed*1664525u+1013904223u;size_t off=seed%SIZE;
        if(i%3==0)off=(RUN*CLUSTER)-((i*17)%8192)-1;
        seed=seed*1664525u+1013904223u;size_t n=1+seed%(256*1024);
        if(n>SIZE-off)n=SIZE-off;
        struct exfat_node node=file;if(i%7==0)node.valid=off+n/2;
        exfat_set_bulk_reader(NULL);assert(exfat_read(&node,off,ref,n));
        exfat_set_bulk_reader(bulk);assert(exfat_read(&node,off,actual,n));assert(!memcmp(ref,actual,n));
        size_t initialized=n;if(node.valid<off+n)initialized=node.valid>off?node.valid-off:0;
        assert(!memcmp(actual,expected+off,initialized));for(size_t j=initialized;j<n;j++)assert(actual[j]==0);
    }
    /* A genuine read failure must still fail, and a broken FAT chain
       cannot be crossed by optimistic sequential I/O. */
    fail_sector=heap+(uint64_t)(base-2+2*RUN)*16;
    assert(!exfat_read(&file,0,actual,SIZE));fail_sector=UINT64_MAX;
    overlay=false;mount(&file);file.contiguous=false;overlay=true;broken=true;exfat_set_bulk_reader(bulk);
    assert(!exfat_read(&file,0,actual,SIZE));
    puts("EXFAT_FRAGMENT_BULK_INTEGRITY_OK 460 ranges, zero tails, I/O and FAT failure");
    fclose(disk);free(normal);free(expected);free(actual);free(ref);return 0;
}
