/* Test-only kernel include. Safe on the uniquely marked synthetic disk;
 * no writes, no user disks, not part of a production kernel by default. */
#include "drives.h"
#define NTFS_TEST_CHUNK 16384u
#define NTFS_TEST_BYTES (4u*1024u*1024u)
static uint8_t ntfs_test_buf[NTFS_TEST_CHUNK];
static uint8_t ntfs_pattern(unsigned off) {
    return (uint8_t)(off*17+(off>>9)*13+29);
}
static uint64_t ntfs_hash(uint64_t h,unsigned off,unsigned n,bool *ok) {
    for (unsigned i=0;i<n;i++) {
        if (ntfs_test_buf[i]!=ntfs_pattern(off+i)) *ok=false;
        h=(h^ntfs_test_buf[i])*UINT64_C(1099511628211);
    }
    return h;
}
static uint32_t ntfs_commands(const struct block_device *d) {
    return d->read_commands?d->read_commands(d->unit):0;
}
static void ntfs_bench_report(const char *name,uint64_t begin,uint32_t commands,const struct block_device *d,uint64_t hash) {
    uint64_t end=0;guest_monotonic_ms(&end);
    print("BASICOS_NTFS_BENCH ");print(name);print(" ms=");number((uint32_t)(end-begin));
    print(" commands=");number(ntfs_commands(d)-commands);
    print(" hash_hi=");number((uint32_t)(hash>>32));print(" hash_lo=");number((uint32_t)hash);print("\n");
}
static bool ntfs_bench_raw(const struct block_device *d,uint64_t *h) {
    bool ok=true;*h=UINT64_C(14695981039346656037);
    for (unsigned off=0;off<NTFS_TEST_BYTES;off+=NTFS_TEST_CHUNK) {
        uint64_t lba=(off<NTFS_TEST_BYTES/2?2048u*8:512u*8)+(off%(NTFS_TEST_BYTES/2))/512;
        for(unsigned i=0;i<NTFS_TEST_CHUNK/512;) {
            unsigned count=d->read_many&&d->bulk_limit>1?d->bulk_limit:1;
            if(count>NTFS_TEST_CHUNK/512-i)count=NTFS_TEST_CHUNK/512-i;
            bool read=count>1?d->read_many(d->unit,lba+i,ntfs_test_buf+(size_t)i*512,count):
                              d->transfer(d->unit,lba+i,ntfs_test_buf+(size_t)i*512,false);
            if(!read)return false;
            i+=count;
        }
        *h=ntfs_hash(*h,off,NTFS_TEST_CHUNK,&ok);
    }
    return ok;
}
static bool ntfs_bench_file(unsigned index,uint64_t *h) {
    bool ok=true;*h=UINT64_C(14695981039346656037);
    for (unsigned off=0;off<NTFS_TEST_BYTES;off+=NTFS_TEST_CHUNK) {
        if(!drive_read(index,off,ntfs_test_buf,NTFS_TEST_CHUNK))return false;
        *h=ntfs_hash(*h,off,NTFS_TEST_CHUNK,&ok);
    }
    return ok;
}
static bool ntfs_bench(const char *arg) {
    unsigned disk=0;const struct block_device *d=NULL;uint8_t block[512];
    for (unsigned i=0;i<disk_target_count();i++) {
        const struct block_device *candidate=disk_device(i);
        if(candidate&&candidate->sectors==65536&&candidate->transfer(candidate->unit,0,block,false)&&
           !memcmp(block+3,"NTFS    ",8)&&!memcmp(block+80,"BASICOSNTFSBENCH",16)) {
            disk=i;d=candidate;break;
        }
    }
    if(!d||!drive_open(disk)||!eq(drive_type(),"NTFS"))return false;
    print("BASICOS_NTFS_BENCH bus=");print(d->bus);print(" bulk_limit=");number(d->bulk_limit);print("\n");
    unsigned file=UINT32_MAX,fragmented=UINT32_MAX,resident=UINT32_MAX;
    for(unsigned i=0;;i++){
        const struct drive_item *f=drive_at(i);
        if(!f)break;
        if(eq(f->name,"bench.bin")&&f->length==NTFS_TEST_BYTES)file=i;
        if(eq(f->name,"fragmented.bin")&&f->length==40u*4096u)fragmented=i;
        if(eq(f->name,"resident.txt")&&f->length==12)resident=i;
    }
    if(file==UINT32_MAX||fragmented==UINT32_MAX||resident==UINT32_MAX||
       !drive_read(resident,0,block,12)||memcmp(block,"BasicOS test",12))return false;
    for(unsigned r=0;r<3;r++){
        uint64_t begin=0,h=0,want=0;if(!guest_monotonic_ms(&begin))return false;
        uint32_t commands=ntfs_commands(d);
        if(!ntfs_bench_raw(d,&h)||h!=UINT64_C(0x0598617bd7e22325))return false;
        want=h;ntfs_bench_report("RAW",begin,commands,d,h);
        if(!guest_monotonic_ms(&begin))return false;
        commands=ntfs_commands(d);
        if(!ntfs_bench_file(file,&h)||h!=want)return false;
        ntfs_bench_report("NTFS",begin,commands,d,h);
    }
    if(!eq(arg,"baseline")) {
        for(unsigned r=0;r<64;r++){
            unsigned off=(r*7919)%(40u*4096u-3333);
            if(!drive_read(fragmented,off,ntfs_test_buf,3333))return false;
            for(unsigned j=0;j<3333;j++){
                unsigned x=off+j;uint8_t expected=x/4096==34||x>=40u*4096u-123?0:ntfs_pattern(x);
                if(ntfs_test_buf[j]!=expected)return false;
            }
        }
    }
    return true;
}
