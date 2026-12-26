/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ntfs.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
enum { MFT_START=32,MFT_END=160 };
static int fd;
static unsigned metadata,calls,bulk,fail_next_write;
static uint64_t fail_read_lba=UINT64_MAX;
static bool rw(unsigned unit,uint64_t lba,void *out,bool write) {
    assert(!unit);++calls;if(lba>=MFT_START&&lba<MFT_END)++metadata;
    if(write&&fail_next_write&&!--fail_next_write)return false;
    if(!write&&lba==fail_read_lba)return false;
    return (write?pwrite(fd,out,512,lba*512):pread(fd,out,512,lba*512))==512;
}
static bool many(unsigned unit,uint64_t lba,void *out,unsigned n) {
    assert(!unit&&n&&n<=32);++bulk;++calls;
    if(lba<=fail_read_lba&&fail_read_lba-lba<n)return false;
    return pread(fd,out,(size_t)n*512,lba*512)==(ssize_t)n*512;
}
static bool sync_disk(unsigned unit) { return !unit&&!fsync(fd); }
static struct ntfs_file find(const char *name) {
    struct ntfs_file f;uint32_t cursor=0;
    while(ntfs_next(5,&cursor,&f)) if(!strcmp(f.name,name))return f;
    assert(0);return f;
}
static uint8_t pattern(size_t i) { return (uint8_t)(i*17+(i>>9)*13+29); }
static uint8_t fragmented(size_t i) {
    return i/4096==34||i>=40*4096-123?0:pattern(i);
}
int main(int argc,char **argv) {
    assert(argc==2);fd=open(argv[1],O_RDWR);assert(fd>=0);
    struct block_device disk={.sectors=65536,.transfer=rw,.flush=sync_disk,.bulk_limit=32,.read_many=many};
    assert(ntfs_mount(&disk,0,disk.sectors));
    struct ntfs_file resident=find("resident.txt"),frag=find("fragmented.bin"),bench=find("bench.bin"),w=find("write.bin");
    uint8_t b[16384],put[8192]; unsigned first;
    metadata=0;assert(ntfs_read(&resident,0,b,12)&&!memcmp(b,"BasicOS test",12));first=metadata;assert(first==2);
    metadata=0;assert(ntfs_read(&resident,3,b,4)&&!memcmp(b,"icOS",4));assert(!metadata);
    metadata=0;bulk=0;assert(ntfs_read(&bench,0,b,sizeof b));assert(metadata==2&&bulk==1);
    metadata=0;bulk=0;assert(ntfs_read(&bench,2096640,b,1536));assert(!metadata&&bulk==1); /* run boundary */
    for(unsigned i=0;i<1536;i++)assert(b[i]==pattern(2096640+i));
    metadata=0;calls=0;assert(ntfs_read(&frag,0,b,1));assert(b[0]==fragmented(0)&&metadata==2);
    metadata=0;calls=0;assert(ntfs_read(&frag,34*4096,b,4096));assert(!metadata&&!calls);
    for(unsigned i=0;i<4096;i++)assert(!b[i]);
    calls=0;assert(ntfs_read(&frag,40*4096-123,b,123));assert(!calls);
    for(unsigned i=0;i<123;i++)assert(!b[i]);
    metadata=0;
    /* Repeated backward and forward seeks beyond the decoded-prefix limit. */
    for (unsigned r=0;r<256;r++) {
        unsigned off=(r*7919)%(40*4096-3333);
        assert(ntfs_read(&frag,off,b,3333));
        for(unsigned i=0;i<3333;i++)assert(b[i]==fragmented(off+i));
    }
    assert(!metadata);
    const char *invalid[]={"bad-run.bin","compressed.bin","encrypted.bin","extension.bin","out-of-bounds.bin"};
    for(unsigned i=0;i<sizeof invalid/sizeof invalid[0];i++) {
        struct ntfs_file f=find(invalid[i]);assert(!ntfs_read(&f,0,b,1));assert(!ntfs_replace(&f,put,f.length));
    }
    struct ntfs_file wrong=bench;wrong.sequence++;
    assert(!ntfs_read(&wrong,0,b,1));assert(!ntfs_read(&bench,bench.length,b,1));
    /* Reads after actual data I/O failure retain error visibility. */
    fail_read_lba=2048*8;assert(!ntfs_read(&bench,0,b,4096));fail_read_lba=UINT64_MAX;
    assert(ntfs_read(&bench,0,b,4096));
    /* Resident metadata and nonresident data must be refreshed after writes. */
    assert(ntfs_read(&resident,0,b,12));
    assert(ntfs_replace(&resident,"BasicOS 2026",12));
    metadata=0;assert(ntfs_read(&resident,0,b,12)&&!memcmp(b,"BasicOS 2026",12));assert(metadata==2);
    assert(ntfs_read(&w,0,b,8192));
    for(unsigned i=0;i<sizeof put;i++)put[i]=pattern(i)^0xa5;
    assert(ntfs_replace(&w,put,sizeof put));
    metadata=0;assert(ntfs_read(&w,0,b,sizeof put)&&!memcmp(b,put,sizeof put));assert(metadata==2);
    /* A partial write failure still invalidates the handle cache. */
    memset(put,0x69,sizeof put);fail_next_write=2;
    assert(!ntfs_replace(&w,put,sizeof put));
    metadata=0;assert(ntfs_read(&w,0,b,512));assert(metadata==2);
    for(unsigned i=0;i<512;i++)assert(b[i]==0x69);
    /* Four-slot bound: churn file handles and revalidate on a miss. */
    for(unsigned i=19;i<=22;i++){char name[30];snprintf(name,sizeof name,"small%u.txt",i);struct ntfs_file f=find(name);assert(ntfs_read(&f,0,b,f.length));}
    metadata=0;assert(ntfs_read(&w,0,b,1)&&metadata==2);
    assert(!ntfs_replace(&frag,put,frag.length)); /* sparse cannot be overwritten or allocated */
    ntfs_unmount();assert(!ntfs_read(&bench,0,b,1));
    assert(ntfs_mount(&disk,0,disk.sectors));assert(!ntfs_read(&bench,0,b,1));
    bench=find("bench.bin");assert(ntfs_read(&bench,0,b,1)&&b[0]==pattern(0));
    assert(!ntfs_mount(&disk,65536,1));assert(!ntfs_read(&bench,0,b,1));
    close(fd);puts("BASICOS_NTFS_CACHE_OK resident, fragmented 40 runs, sparse/initialized tails, bulk, write/error invalidation, stale mount, bounds");
}
