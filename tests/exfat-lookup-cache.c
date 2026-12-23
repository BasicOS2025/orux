/* SPDX-License-Identifier: GPL-2.0-only */
/* Verify actual exFAT directory cache reads and write invalidation using
   an existing BasicOS disk image. Writes go to an in-memory overlay only. */
#include "../src/exfat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static FILE *disk;
static unsigned reads,writes;
static struct {uint64_t lba;uint8_t data[512];} overlay[256];
static unsigned used;
static bool read_lba(uint64_t lba,uint8_t *out){
    ++reads;
    for(unsigned i=0;i<used;i++)if(overlay[i].lba==lba){memcpy(out,overlay[i].data,512);return true;}
    return lba<=0x7fffffff/512&&fseek(disk,(long)(lba*512),SEEK_SET)==0&&fread(out,1,512,disk)==512;
}
static bool write_lba(uint64_t lba,const uint8_t *out){
    ++writes;unsigned i=0;while(i<used&&overlay[i].lba!=lba)++i;
    if(i==used){if(used==256)return false;overlay[used++].lba=lba;}
    memcpy(overlay[i].data,out,512);return true;
}
int main(int argc,char **argv){
    assert(argc==2);disk=fopen(argv[1],"rb");assert(disk);
    uint8_t mbr[512];assert(read_lba(0,mbr));
    uint32_t start=le32(mbr+446+16+8),size=le32(mbr+446+16+12);
    struct exfat_node apps,usr,share,missing,newdir,found;
    assert(exfat_mount(start,size,read_lba,write_lba,&apps));
    assert(exfat_find(exfat_root(),"usr",&usr));
    unsigned before=reads;assert(exfat_find(&usr,"share",&share));unsigned first=reads-before;
    before=reads;for(unsigned i=0;i<1000;i++)assert(exfat_find(&usr,"SHARE",&found)&&found.cluster==share.cluster);
    assert(reads==before);
    const char *name="CacheProbeNative";
    assert(!exfat_find(&apps,name,&missing));before=reads;
    for(unsigned i=0;i<1000;i++)assert(!exfat_find(&apps,"CACHEPROBENATIVE",&missing));
    assert(reads==before);
    assert(exfat_mkdir(&apps,name,&newdir));
    assert(exfat_find(&apps,"CACHEPROBENATIVE",&found)&&found.cluster==newdir.cluster&&found.directory);
    assert(exfat_unlink(&apps,&found));assert(!exfat_find(&apps,name,&missing));
    assert(writes&&used);printf("EXFAT_LOOKUP_CACHE_OK initial reads=%u repeat reads=0 overlay writes=%u\n",first,writes);
    fclose(disk);return 0;
}
