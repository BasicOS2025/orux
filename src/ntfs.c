/* SPDX-License-Identifier: GPL-2.0-only */
#include "ntfs.h"

/* NTFS 3.x, 512-byte sectors. Keep the MFT run list separate from the
 * current record. No allocation or changes to directory indexes. */
static struct block_device device;
static uint64_t base,limit;
static uint32_t stride,record_size,records;
static uint8_t mft[4096],record[4096];
static bool writable;
static bool sector(uint64_t lba,void *data,bool write) {
    return lba<limit&&device.transfer(device.unit,base+lba,data,write);
}
static bool fixup(uint8_t *r,bool encode) {
    unsigned off=le16(r+4),n=le16(r+6);
    if (memcmp(r,"FILE",4)||n!=1+record_size/512||off<42||off+2*n>le16(r+20)||
        le16(r+20)>record_size||le32(r+24)>record_size) return false;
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
                if (length<64||le16(a+32)<64||le16(a+32)>=length||disk_le64(a+16)) return NULL;
            } else if (le16(a+20)<24||le16(a+20)>length||le32(a+16)>length-le16(a+20)) return NULL;
            return a;
        }
        off+=length;
    }
    return NULL;
}
static uint64_t little(const uint8_t *p,unsigned n) {
    uint64_t value=0;
    while (n) value=(value<<8)|p[--n];
    return value;
}
static bool locate(const uint8_t *a,uint64_t index,uint64_t *lba) {
    unsigned pos=le16(a+32),end=le32(a+4);
    uint64_t cluster=0;
    while (pos<end&&a[pos]) {
        unsigned n=a[pos]&15,d=a[pos]>>4; ++pos;
        if (!n||n>8||!d||d>8||pos+n+d>end) return false;
        uint64_t count=little(a+pos,n);
        pos+=n;
        uint64_t delta=little(a+pos,d);
        if (d<8&&(a[pos+d-1]&128)) delta|=UINT64_MAX<<(8*d);
        pos+=d;
        cluster+=delta;
        if (!count||cluster>=(limit>>__builtin_ctz(stride))||count>(limit>>__builtin_ctz(stride))-cluster) return false;
        if (index<count*stride) { *lba=cluster*stride+index; return true; }
        index-=count*stride;
    }
    return false;
}
static bool load(uint32_t number) {
    uint8_t *data=attribute(mft,128);
    if (number>=records||!data||!data[8]) return false;
    for (unsigned i=0;i<record_size;i+=512) {
        uint64_t lba;
        if (!locate(data,((uint64_t)number*record_size+i)>>9,&lba)||!sector(lba,record+i,false)) return false;
    }
    return fixup(record,false)&&(le16(record+22)&1)&&!disk_le64(record+32);
}
bool ntfs_mount(const struct block_device *disk,uint64_t start,uint64_t sectors) {
    uint8_t boot[512];
    records=0; writable=false;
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
    if (!data||!data[8]) return false;
    uint64_t count=disk_le64(data+48)>>__builtin_ctz(record_size);
    if (count<16||count>UINT32_MAX||count>limit) return false;
    records=(uint32_t)count;
    if (load(3)) {
        uint8_t *info=attribute(record,112);
        if (info&&!info[8]&&le32(info+16)>=12) {
            uint8_t *v=info+le16(info+20);
            writable=v[8]==3&&!le16(v+10);
        }
    }
    return load(5);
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
        file->number=id; file->sequence=le16(record+16);
        file->directory=!!(le16(record+22)&2);
        a=attribute(record,128);
        file->length=!a?0:a[8]?disk_le64(a+48):le32(a+16);
        return true;
    }
    return false;
}
static bool transfer(const struct ntfs_file *f,size_t offset,uint8_t *buf,size_t length,bool write) {
    if (f->number<16||f->directory||offset>f->length||length>f->length-offset||
        !load(f->number)||le16(record+16)!=f->sequence||(le16(record+22)&2)) return false;
    uint8_t *a=attribute(record,128);
    if (!a||le16(a+12)||attribute(record,32)) return false;
    if (!a[8]) {
        if (f->length!=le32(a+16)) return false;
        uint8_t *value=a+le16(a+20)+offset;
        if (!write) { memcpy(buf,value,length); return true; }
        memcpy(value,buf,length);
        if (!fixup(record,true)) return false;
        for (unsigned i=0;i<record_size;i+=512) {
            uint64_t lba;
            if (!locate(attribute(mft,128),((uint64_t)f->number*record_size+i)>>9,&lba)||
                !sector(lba,record+i,true)) return false;
        }
        return true;
    }
    if (f->length!=disk_le64(a+48)||f->length!=disk_le64(a+56)) return false;
    while (length) {
        uint64_t lba;
        uint8_t block[512];
        unsigned skip=offset&511,n=512-skip;
        if (n>length) n=length;
        if (!locate(a,offset>>9,&lba)||!sector(lba,block,false)) return false;
        if (write) {
            memcpy(block+skip,buf,n);
            if (!sector(lba,block,true)) return false;
        } else memcpy(buf,block+skip,n);
        length-=n; offset+=n; buf+=n;
    }
    return true;
}
bool ntfs_read(const struct ntfs_file *f,size_t offset,void *data,size_t n) {
    return transfer(f,offset,data,n,false);
}
bool ntfs_replace(const struct ntfs_file *f,const void *data,size_t n) {
    return writable&&n==f->length&&transfer(f,0,(uint8_t *)data,n,true)&&device.flush(device.unit);
}
