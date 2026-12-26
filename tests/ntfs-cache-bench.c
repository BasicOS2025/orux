/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "ntfs.h"
#include <assert.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
enum { BLOCK=512, CHUNK=16384, BENCH_SIZE=4*1024*1024, MFT_START=32, MFT_END=160 };
static int fd;
static uint64_t calls,metadata_calls,bulk_calls,sectors_read;
static bool rw(unsigned unit,uint64_t lba,void *out,bool write) {
    assert(!unit);
    if (!write) { ++calls;++sectors_read;if(lba>=MFT_START&&lba<MFT_END)++metadata_calls; }
    return (write?pwrite(fd,out,BLOCK,lba*BLOCK):pread(fd,out,BLOCK,lba*BLOCK))==BLOCK;
}
static bool many(unsigned unit,uint64_t lba,void *out,unsigned count) {
    assert(!unit&&count&&count<=CHUNK/BLOCK);
    ++calls;++bulk_calls; sectors_read+=count;
    if (lba>=MFT_START&&lba<MFT_END)++metadata_calls;
    return pread(fd,out,(size_t)count*BLOCK,lba*BLOCK)==(ssize_t)count*BLOCK;
}
static bool sync_disk(unsigned unit) { return !unit&&!fsync(fd); }
static void reset(void) { calls=metadata_calls=bulk_calls=sectors_read=0; }
static uint64_t nanos(void) {
    struct timespec t;assert(!clock_gettime(CLOCK_MONOTONIC,&t));return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
static uint64_t hash(uint64_t h,const uint8_t *buf,size_t n) {
    for (size_t i=0;i<n;i++) { h^=buf[i];h*=UINT64_C(1099511628211); }return h;
}
static uint8_t pattern(size_t i) { return (uint8_t)(i*17+(i>>9)*13+29); }
static uint64_t bench_hash_raw(void) {
    uint64_t h=UINT64_C(14695981039346656037);
    uint8_t b[CHUNK];
    for (size_t i=0;i<BENCH_SIZE;i+=sizeof b) {
        uint64_t lba=(i<BENCH_SIZE/2?2048u*8:512u*8)+(i%(BENCH_SIZE/2))/512;
        assert(many(0,lba,b,sizeof b/BLOCK));
        for(size_t j=0;j<sizeof b;j++)assert(b[j]==pattern(i+j));
        h=hash(h,b,sizeof b);
    }
    return h;
}
static uint64_t bench_hash_ntfs(const struct ntfs_file *f) {
    uint64_t h=UINT64_C(14695981039346656037);uint8_t b[CHUNK];
    for (size_t i=0;i<BENCH_SIZE;i+=sizeof b) {
        assert(ntfs_read(f,i,b,sizeof b));
        for (size_t j=0;j<sizeof b;j++) assert(b[j]==pattern(i+j));
        h=hash(h,b,sizeof b);
    }
    return h;
}
static void report(const char *label,uint64_t elapsed,uint64_t h) {
    printf("%s elapsed_ms=%.3f MiB/s=%.2f calls=%" PRIu64 " metadata=%" PRIu64 " bulk=%" PRIu64 " sectors=%" PRIu64 " hash=%016" PRIx64 "\n",
           label,elapsed/1e6,4e9/(double)elapsed,calls,metadata_calls,bulk_calls,sectors_read,h);
}
int main(int argc,char **argv) {
    assert(argc==2);fd=open(argv[1],O_RDONLY);assert(fd>=0);
    struct block_device disk={.sectors=65536,.transfer=rw,.flush=sync_disk,.bulk_limit=CHUNK/BLOCK,.read_many=many};
    assert(ntfs_mount(&disk,0,disk.sectors));
    struct ntfs_file f;uint32_t cur=0;bool found=false;
    while(ntfs_next(5,&cur,&f)) if (!strcmp(f.name,"bench.bin")) { found=true;break; }
    assert(found&&f.length==BENCH_SIZE);
    uint64_t want=0;
    for(unsigned r=0;r<3;r++) {
        reset();uint64_t start=nanos();want=bench_hash_raw();report("RAW",nanos()-start,want);
        reset();start=nanos();uint64_t got=bench_hash_ntfs(&f);report("NTFS",nanos()-start,got);assert(got==want);
    }
    close(fd);
}
