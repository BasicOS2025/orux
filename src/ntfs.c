/* SPDX-License-Identifier: GPL-2.0-only */
#include "ntfs.h"

/* NTFS 3.x, 512-byte sectors. No allocation or directory-index changes.
 * Metadata is cached in four small handle-keyed slots, not per directory
 * row. Keep MFT mapping separate; records remain valid until this driver
 * writes or the volume is unmounted/remounted. */
enum { NTFS_CACHE_SLOTS=4, NTFS_CACHED_EXTENTS=32 };
static struct block_device device;
static uint64_t base,limit,mount_generation;
static uint32_t stride,record_size,records;
static unsigned mft_data_offset;
static uint8_t mft[4096],record[4096];
static bool writable;

/* Indexes and lengths are measured in sectors, not clusters. UINT64_MAX
 * is a sparse mapping (never passed to the block driver). Cache the first
 * 32 decoded runs and a rotating extent cursor for unusually fragmented
 * files. The complete mapping pairs stay in the cached record, so a
 * long runlist needs no heap allocation or unchecked truncation. */
struct extent { uint64_t logical,physical,count; };
struct run_cursor { uint64_t logical,cluster; unsigned pos; };
struct run_map {
    struct extent extent[NTFS_CACHED_EXTENTS],last;
    struct run_cursor tail,cursor;
    uint64_t sectors;
    unsigned count;
};
struct data_cache {
    uint8_t bytes[4096];
    struct run_map map;
    uint64_t initialized,length;
    uint32_t number;
    uint16_t sequence,attr_offset;
    bool valid,resident;
};
static struct run_map mft_map;
static struct data_cache cache[NTFS_CACHE_SLOTS];
static unsigned next_cache;
static void invalidate(void) {
    for (unsigned i=0;i<NTFS_CACHE_SLOTS;i++) cache[i].valid=false;
    next_cache=0;
}
void ntfs_unmount(void) {
    invalidate();
    ++mount_generation;
    records=0; writable=false;
}
static bool sector(uint64_t lba,void *data,bool write) {
    return lba<limit&&device.transfer(device.unit,base+lba,data,write);
}
static bool fixup(uint8_t *r,bool encode) {
    unsigned off=le16(r+4),n=le16(r+6);
    if (memcmp(r,"FILE",4)||n!=1+record_size/512||off<42||off+2*n>le16(r+20)||
        le16(r+20)>record_size||le32(r+24)>record_size||le16(r+20)>le32(r+24)) return false;
    uint16_t tag=le16(r+off);
    if (encode) {
        tag=tag>=65534?1:tag+1;
        memcpy(r+off,&tag,2);
    }
    for (unsigned i=1;i<n;i++) {
        uint8_t *end=r+512*i-2;
        if (encode) {
            memcpy(r+off+2*i,end,2);
            memcpy(end,&tag,2);
        } else {
            if (le16(end)!=tag) return false;
            memcpy(end,r+off+2*i,2);
        }
    }
    return true;
}
static uint8_t *attribute(uint8_t *r,unsigned type) {
    unsigned used=le32(r+24);
    for (unsigned off=le16(r+20);off+24<=used;) {
        uint8_t *a=r+off;
        unsigned length=le32(a+4);
        if (le32(a)==UINT32_MAX||length<24||length>used-off) return NULL;
        if (le32(a)==type&&!a[9]) {
            if (a[8]) {
                if (a[8]!=1||length<64||le16(a+32)<64||le16(a+32)>=length||disk_le64(a+16)) return NULL;
            } else if (le16(a+20)<24||le16(a+20)>length||le32(a+16)>length-le16(a+20)) return NULL;
            return a;
        }
        off+=length;
    }
    return NULL;
}
/* Refuse attribute-list extensions and ambiguous or malformed unnamed
 * data attributes. The old helper alone cannot distinguish a malformed
 * attribute from an absent one. */
static bool supported_stream(uint8_t *r) {
    unsigned off=le16(r+20),used=le32(r+24),data_count=0;
    while (off+4<=used) {
        uint8_t *a=r+off;
        unsigned type=le32(a);
        if (type==UINT32_MAX) return data_count==1;
        if (off+24>used) return false;
        unsigned length=le32(a+4);
        if (length<24||length>used-off||(length&7)||type==32) return false;
        if (type==128&&!a[9]) ++data_count;
        off+=length;
    }
    return false;
}
static uint64_t little(const uint8_t *p,unsigned n) {
    uint64_t value=0;
    while (n) value=(value<<8)|p[--n];
    return value;
}
/* Decode one bounded mapping pair. LCN deltas are signed; sparse pairs
 * carry no LCN and do not change the previous LCN. */
static bool next_extent(const uint8_t *a,struct run_cursor *c,struct extent *e,bool sparse) {
    unsigned pos=c->pos,end=le32(a+4);
    if (pos>=end||!a[pos]) return false;
    unsigned n=a[pos]&15,d=a[pos]>>4; ++pos;
    if (!n||n>8||d>8||(!d&&!sparse)||pos+n+d>end) return false;
    uint64_t count=little(a+pos,n);
    pos+=n;
    if (!count||count>UINT64_MAX/stride) return false;
    uint64_t span=count*stride;
    if (span>UINT64_MAX-c->logical) return false;
    uint64_t physical=UINT64_MAX;
    if (d) {
        uint64_t delta=little(a+pos,d);
        if (a[pos+d-1]&128) {
            if (d<8) delta|=UINT64_MAX<<(8*d);
            uint64_t magnitude=0-delta;
            if (magnitude>c->cluster) return false;
            c->cluster-=magnitude;
        } else {
            if (delta>UINT64_MAX-c->cluster) return false;
            c->cluster+=delta;
        }
        uint64_t clusters=limit>>__builtin_ctz(stride);
        if (c->cluster>=clusters||count>clusters-c->cluster) return false;
        physical=c->cluster*stride;
    }
    *e=(struct extent){.logical=c->logical,.physical=physical,.count=span};
    c->logical+=span; c->pos=pos+d;
    return true;
}
static bool build_map(const uint8_t *a,struct run_map *map,bool sparse) {
    memset(map,0,sizeof(*map));
    struct run_cursor c={.pos=le16(a+32)};
    unsigned end=le32(a+4);
    if (disk_le64(a+16)||!stride||c.pos>=end) return false;
    while (c.pos<end&&a[c.pos]) {
        struct extent e;
        if (!next_extent(a,&c,&e,sparse)) return false;
        if (map->count<NTFS_CACHED_EXTENTS) {
            map->extent[map->count++]=e;
            map->tail=c;
        }
    }
    /* Demand a terminator and a complete lowest-to-highest VCN mapping;
     * an attribute list / extension is not supported by this driver. */
    if (c.pos>=end||!c.logical||disk_le64(a+24)!=c.logical/stride-1) return false;
    map->sectors=c.logical;
    map->cursor=map->tail;
    return true;
}
static bool in_extent(const struct extent *e,uint64_t index) {
    return index>=e->logical&&index-e->logical<e->count;
}
static bool locate(const uint8_t *a,struct run_map *map,uint64_t index,struct extent *e,bool sparse) {
    if (index>=map->sectors) return false;
    if (in_extent(&map->last,index)) { *e=map->last; return true; }
    /* Binary search the bounded decoded prefix. */
    unsigned lo=0,hi=map->count;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        const struct extent *t=&map->extent[mid];
        if (index<t->logical) hi=mid;
        else if (!in_extent(t,index)) lo=mid+1;
        else { *e=*t; return true; }
    }
    /* Overflow of the fixed extent table: resume decoding from the last
     * tail extent; restart only on a backward seek. No metadata I/O. */
    struct run_cursor c=index>=map->cursor.logical?map->cursor:map->tail;
    while (c.pos<le32(a+4)&&a[c.pos]) {
        if (!next_extent(a,&c,e,sparse)) return false;
        if (in_extent(e,index)) {
            map->last=*e; map->cursor=c;
            return true;
        }
    }
    return false;
}
static bool mft_sector(uint32_t number,unsigned offset,uint64_t *lba) {
    const uint8_t *data=mft+mft_data_offset;
    struct extent e;
    uint64_t index=((uint64_t)number*record_size+offset)>>9;
    if (!locate(data,&mft_map,index,&e,false)||e.physical==UINT64_MAX) return false;
    *lba=e.physical+index-e.logical;
    return true;
}
static bool load(uint32_t number) {
    if (number>=records) return false;
    for (unsigned i=0;i<record_size;i+=512) {
        uint64_t lba;
        if (!mft_sector(number,i,&lba)||!sector(lba,record+i,false)) return false;
    }
    return fixup(record,false)&&(le16(record+22)&1)&&!disk_le64(record+32);
}
bool ntfs_mount(const struct block_device *disk,uint64_t start,uint64_t sectors) {
    uint8_t boot[512];
    ntfs_unmount();
    if (!disk||!disk->transfer) return false;
    device=*disk; base=start; limit=sectors;
    if (start>=disk->sectors||sectors>disk->sectors-start||!sector(0,boot,false)||
        memcmp(boot+3,"NTFS    ",8)||le16(boot+11)!=512||le16(boot+510)!=0xaa55) return false;
    stride=boot[13];
    if (!stride||(stride&(stride-1))||stride>128||disk_le64(boot+40)>limit) return false;
    int code=(int8_t)boot[64];
    if (code < -12) return false;
    record_size=code<0?1u<<-code:(unsigned)code*stride*512;
    uint64_t first=disk_le64(boot+48);
    if (record_size<512||(record_size&(record_size-1))||record_size>sizeof(mft)||first>=(limit>>__builtin_ctz(stride))) return false;
    for (unsigned i=0;i<record_size;i+=512)
        if (!sector(first*stride+i/512,mft+i,false)) return false;
    if (!fixup(mft,false)) return false;
    uint8_t *data=attribute(mft,128);
    if (!data||!data[8]||le16(data+12)||!supported_stream(mft)||!build_map(data,&mft_map,false)) return false;
    mft_data_offset=(unsigned)(data-mft);
    uint64_t count=disk_le64(data+48)>>__builtin_ctz(record_size);
    if (count<16||count>UINT32_MAX||count>limit||
        count>mft_map.sectors/(record_size/512)) return false;
    records=(uint32_t)count;
    if (load(3)) {
        uint8_t *info=attribute(record,112);
        if (info&&!info[8]&&le32(info+16)>=12) {
            uint8_t *v=info+le16(info+20);
            writable=v[8]==3&&!le16(v+10);
        }
    }
    if (!load(5)) { records=0; writable=false; return false; }
    return true;
}
bool ntfs_next(uint32_t parent,uint32_t *cursor,struct ntfs_file *file) {
    if (*cursor<16) *cursor=16;
    while (*cursor<records) {
        unsigned id=(*cursor)++;
        if (!load(id)) continue;
        uint8_t *a=attribute(record,48);
        if (!a||a[8]||le32(a+16)<66) continue;
        uint8_t *name=a+le16(a+20);
        if ((disk_le64(name)&0xffffffffffffULL)!=parent||66u+2u*name[64]>le32(a+16)) continue;
        unsigned at=0;
        for (unsigned j=0;j<name[64]&&at+3<sizeof(file->name);j++) {
            unsigned c=le16(name+66+2*j);
            if (c<32||(c>=0xd800&&c<=0xdfff)) c='?';
            if (c>=2048) file->name[at++]=0xe0|(c>>12);
            if (c>=128) file->name[at++]=(c>=2048?0x80:0xc0)|((c>>6)&63);
            file->name[at++]=c<128?c:0x80|(c&63);
        }
        file->name[at]=0;
        file->mount_generation=mount_generation;
        file->number=id; file->sequence=le16(record+16);
        file->directory=!!(le16(record+22)&2);
        a=attribute(record,128);
        file->length=!a?0:a[8]?disk_le64(a+48):le32(a+16);
        return true;
    }
    return false;
}
static bool valid_handle(const struct ntfs_file *f,size_t offset,size_t length) {
    return f&&f->mount_generation==mount_generation&&f->number>=16&&
           f->number<records&&!f->directory&&offset<=f->length&&length<=f->length-offset&&
           length<=SIZE_MAX-offset;
}
static struct data_cache *open_cached(const struct ntfs_file *f) {
    for (unsigned i=0;i<NTFS_CACHE_SLOTS;i++) {
        struct data_cache *c=&cache[i];
        if (c->valid&&c->number==f->number&&c->sequence==f->sequence&&c->length==f->length)
            return c;
    }
    if (!load(f->number)||le16(record+16)!=f->sequence||(le16(record+22)&2)) return NULL;
    uint8_t *a=attribute(record,128);
    if (!a||!supported_stream(record)) return NULL;
    unsigned flags=le16(a+12);
    /* Only uncompressed, unencrypted unnamed streams. Sparse reads and
     * uninitialized tails return zero; replacement still disallows holes. */
    if (flags&~0x8000u) return NULL;
    struct data_cache *c=&cache[next_cache++%NTFS_CACHE_SLOTS];
    c->valid=false;
    c->resident=!a[8]; c->length=f->length;
    if (c->resident) {
        if (flags||f->length!=le32(a+16)) return NULL;
        c->initialized=f->length;
    } else {
        c->initialized=disk_le64(a+56);
        if (f->length!=disk_le64(a+48)||c->initialized>f->length||le16(a+34)||
            !build_map(a,&c->map,!!(flags&0x8000))||
            (f->length>>9)+(!!(f->length&511))>c->map.sectors) return NULL;
    }
    memcpy(c->bytes,record,record_size);
    c->attr_offset=(uint16_t)(a-record); c->number=f->number; c->sequence=f->sequence;
    c->valid=true;
    return c;
}
static bool mapped_read(struct data_cache *c,size_t offset,uint8_t *buf,size_t length) {
    uint8_t *a=c->bytes+c->attr_offset;
    if (c->resident) { memcpy(buf,a+le16(a+20)+offset,length); return true; }
    bool sparse=!!(le16(a+12)&0x8000);
    while (length) {
        if ((uint64_t)offset>=c->initialized) { memset(buf,0,length); return true; }
        size_t remaining=length;
        if (remaining>c->initialized-offset) remaining=(size_t)(c->initialized-offset);
        uint64_t index=(uint64_t)offset>>9;
        struct extent e;
        if (!locate(a,&c->map,index,&e,sparse)) return false;
        uint64_t sectors=e.count-(index-e.logical);
        unsigned skip=offset&511;
        size_t n=512-skip;
        if (n>remaining) n=remaining;
        if (!skip&&remaining>=512) {
            unsigned count=device.read_many&&device.bulk_limit>1?device.bulk_limit:1;
            if (count>remaining/512) count=(unsigned)(remaining/512);
            if (count>sectors) count=(unsigned)sectors;
            n=(size_t)count*512;
            if (e.physical==UINT64_MAX) memset(buf,0,n);
            else {
                uint64_t lba=e.physical+index-e.logical;
                if (lba>=limit||count>limit-lba) return false;
                if (count>1) {
                    if (!device.read_many(device.unit,base+lba,buf,count)) return false;
                } else if (!sector(lba,buf,false)) return false;
            }
        } else if (e.physical==UINT64_MAX) memset(buf,0,n);
        else {
            uint8_t block[512];
            if (!sector(e.physical+index-e.logical,block,false)) return false;
            memcpy(buf,block+skip,n);
        }
        length-=n; offset+=n; buf+=n;
    }
    return true;
}
bool ntfs_read(const struct ntfs_file *f,size_t offset,void *data,size_t n) {
    if (!valid_handle(f,offset,n)||(!data&&n)) return false;
    struct data_cache *c=open_cached(f);
    return c&&(!n||mapped_read(c,offset,data,n));
}
bool ntfs_replace(const struct ntfs_file *f,const void *data,size_t n) {
    if (!valid_handle(f,0,n)||!writable||!device.flush||n!=f->length||(!data&&n)) return false;
    /* Invalidate before attempting a write, including partial failures.
     * This driver only supports same-size writes; no allocation, sparse,
     * uninitialized, compressed or encrypted writes. */
    invalidate();
    if (!load(f->number)||le16(record+16)!=f->sequence||(le16(record+22)&2)) return false;
    uint8_t *a=attribute(record,128);
    if (!a||le16(a+12)||!supported_stream(record)) return false;
    if (!a[8]) {
        if (f->length!=le32(a+16)) return false;
        if (n) memcpy(a+le16(a+20),data,n);
        if (!fixup(record,true)) return false;
        for (unsigned i=0;i<record_size;i+=512) {
            uint64_t lba;
            if (!mft_sector(f->number,i,&lba)||!sector(lba,record+i,true)) return false;
        }
    } else {
        if (f->length!=disk_le64(a+48)||f->length!=disk_le64(a+56)||le16(a+34)) return false;
        struct run_map map;
        if (!build_map(a,&map,false)||(f->length>>9)+(!!(f->length&511))>map.sectors) return false;
        const uint8_t *buf=data;
        for (size_t offset=0;offset<n;) {
            struct extent e;
            uint8_t block[512];
            unsigned count=n-offset>=512?512:(unsigned)(n-offset);
            if (!locate(a,&map,(uint64_t)offset>>9,&e,false)||e.physical==UINT64_MAX) return false;
            uint64_t lba=e.physical+((uint64_t)offset>>9)-e.logical;
            if (count<512&&!sector(lba,block,false)) return false;
            memcpy(block,buf+offset,count);
            if (!sector(lba,block,true)) return false;
            offset+=count;
        }
    }
    return device.flush(device.unit);
}
