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
static bool fail_reads;
static struct {uint64_t lba;uint8_t data[512];} overlay[256];
static unsigned used;
static bool read_lba(uint64_t lba,uint8_t *out){
    ++reads;if(fail_reads)return false;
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
    assert(exfat_find_path("/usr/share",&share));
    unsigned before=reads;
    for(unsigned i=0;i<2000;i++)assert(exfat_find_path("/usr/share",&found)&&found.cluster==share.cluster);
    assert(reads==before);
    assert(exfat_find_path("/usr/SHARE/",&found)&&found.cluster==share.cluster);
    assert(!exfat_find_path("/usr//share",&missing));
    assert(!exfat_find_path("/usr/../share",&missing));
    fail_reads=true;
    assert(!exfat_find_path("/apps/TransientIOFailure",&missing));
    fail_reads=false;before=reads;
    assert(!exfat_find_path("/apps/TransientIOFailure",&missing));
    assert(reads>before);before=reads;
    for(unsigned i=0;i<2000;i++)assert(!exfat_find_path("/apps/TransientIOFailure",&missing));
    assert(reads==before);
    const char *name="CacheProbeNative";
    assert(!exfat_find_path("/apps/CacheProbeNative",&missing));before=reads;
    for(unsigned i=0;i<2000;i++)assert(!exfat_find_path("/apps/CacheProbeNative",&missing));
    assert(reads==before);
    assert(exfat_mkdir(&apps,name,&newdir));
    assert(exfat_find_path("/apps/CacheProbeNative",&found)&&found.cluster==newdir.cluster&&found.directory);
    assert(exfat_unlink(&apps,&found));assert(!exfat_find_path("/apps/CacheProbeNative",&missing));
    assert(writes&&used);
    printf("EXFAT_FULL_PATH_CACHE_OK positive/negative hits, transient I/O retry, create/delete invalidation, overlay writes=%u\n",writes);
    fclose(disk);return 0;
}
