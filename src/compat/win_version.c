/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_version.h"

enum { INFO_SIZE=1, INFO_READ, INFO_QUERY };
enum { MISSING_FILE=2, BAD_ARGUMENT=87, SMALL_BUFFER=122, MISSING_RESOURCE=1812 };
struct section { uint32_t rva, offset, length; };
struct resource {
    unsigned file, sections;
    uint32_t directory, directory_size;
    struct section section[32];
};
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t length) {
    return address?guest->memory(guest->context,address,length):NULL;
}
static void store(uint8_t *p,uint64_t value,unsigned bytes) {
    for (unsigned i=0;i<bytes;++i) p[i]=(uint8_t)(value>>(8*i));
}
static unsigned lower(unsigned ch) { return ch>='A'&&ch<='Z'?ch+32:ch; }
static bool same_file(const char *a,const char *b) {
    while (*a&&*b&&lower((uint8_t)*a)==lower((uint8_t)*b)) { ++a; ++b; }
    return !*a&&!*b;
}
static bool filename(const struct win_guest *guest,uint64_t address,char out[64]) {
    for (unsigned i=0;i<64;++i) {
        if (address>UINT64_MAX-2*i) return false;
        const uint8_t *ch=win_guest_input(guest,address+2*i,2);
        if (!ch) return false;
        unsigned c=le16(ch);
        if (!c) { out[i]=0; return i!=0; }
        if (c<32||c>126||c=='/'||c=='\\'||c==':') return false;
        out[i]=(char)c;
    }
    return false;
}
static bool rva_to_offset(const struct resource *resource,uint32_t rva,uint32_t size,uint32_t *offset) {
    for (unsigned i=0;i<resource->sections;++i) {
        const struct section *s=&resource->section[i];
        if (rva<s->rva||rva-s->rva>s->length||size>s->length-(rva-s->rva)) continue;
        if (rva-s->rva>UINT32_MAX-s->offset) return false;
        *offset=s->offset+(rva-s->rva);
        return true;
    }
    return false;
}
static bool open_pe(unsigned file,struct resource *r) {
    uint8_t dos[64], coff[24], opt[240], header[40];
    if (!disk_read_at(file,0,dos,sizeof(dos))||memcmp(dos,"MZ",2)) return false;
    uint32_t pe=le32(dos+60);
    if (pe>UINT32_MAX-sizeof(coff)-1024-32*40||
        !disk_read_at(file,pe,coff,sizeof(coff))||memcmp(coff,"PE\0\0",4)) return false;
    unsigned count=le16(coff+6), optsize=le16(coff+20);
    uint32_t opt_offset=pe+sizeof(coff);
    unsigned read_size=optsize<sizeof(opt)?optsize:sizeof(opt);
    if (read_size<2||optsize>1024||!count||count>32||!disk_read_at(file,opt_offset,opt,read_size)) return false;
    unsigned dirs=le16(opt)==0x20b?112:le16(opt)==0x10b?96:0;
    if (!dirs||read_size<dirs+24||le32(opt+dirs-4)<3) return false;
    *r=(struct resource){.file=file,.sections=count,.directory=le32(opt+dirs+16),
                        .directory_size=le32(opt+dirs+20)};
    if (!r->directory||r->directory_size<16) return false;
    for (unsigned i=0;i<count;++i) {
        if (!disk_read_at(file,opt_offset+optsize+i*40,header,sizeof(header))) return false;
        r->section[i]=(struct section){le32(header+12),le32(header+20),le32(header+16)};
    }
    return true;
}
static bool from_tree(const struct resource *r,uint32_t offset,uint8_t *bytes,unsigned size) {
    uint32_t source;
    return offset<=r->directory_size&&size<=r->directory_size-offset&&offset<=UINT32_MAX-r->directory&&
        rva_to_offset(r,r->directory+offset,size,&source)&&disk_read_at(r->file,source,bytes,size);
}
static bool select_id(const struct resource *r,uint32_t directory,uint32_t wanted,bool first_ok,
                      bool folder,uint32_t *selected) {
    uint8_t header[16], entry[8];
    if (!from_tree(r,directory,header,sizeof(header))) return false;
    unsigned names=le16(header+12), ids=le16(header+14);
    if ((names+ids)*8u>r->directory_size-directory-16) return false;
    bool found=false;
    for (unsigned i=names;i<names+ids;++i) {
        if (!from_tree(r,directory+16+i*8,entry,sizeof(entry))) return false;
        uint32_t name=le32(entry), destination=le32(entry+4);
        if ((name&0x80000000u)||((destination>>31)!=folder)) continue;
        if (name==wanted||(!found&&first_ok)) {
            *selected=destination&0x7fffffffu;
            found=true;
            if (name==wanted) break;
        }
    }
    return found;
}
static bool version_blob(unsigned file,uint32_t *offset,uint32_t *length) {
    struct resource r;
    uint32_t type,name,language;
    uint8_t data[16], header[6];
    if (!open_pe(file,&r)||!select_id(&r,0,16,false,true,&type)||
        !select_id(&r,type,1,true,true,&name)||
        !select_id(&r,name,0x409,true,false,&language)||!from_tree(&r,language,data,sizeof(data))) return false;
    uint32_t size=le32(data+4);
    if (size<sizeof(header)||!rva_to_offset(&r,le32(data),size,offset)||
        !disk_read_at(file,*offset,header,sizeof(header))) return false;
    uint32_t valid=le16(header);
    if (valid<sizeof(header)||valid>size) return false;
    *length=valid;
    return true;
}
struct block {
    unsigned end, key, chars, value, units, next_child;
};
static bool block_at(const uint8_t *root,unsigned end,unsigned start,struct block *out) {
    if (start>end||end-start<6) return false;
    unsigned bytes=le16(root+start), units=le16(root+start+2), kind=le16(root+start+4);
    if (bytes<6||bytes>end-start||kind>1) return false;
    end=start+bytes;
    unsigned key=start+6, stop=key;
    while (stop+2<=end&&le16(root+stop)) stop+=2;
    if (stop+2>end) return false;
    unsigned value=(stop+5)&~3u, length=kind?units*2:units;
    if (!length&&value>end) value=end;
    if (value>end||length>end-value) return false;
    *out=(struct block){end,key,(stop-key)/2,value,units,(value+length+3)&~3u};
    return true;
}
static bool key_match(const uint8_t *root,const struct block *block,const uint16_t *name,unsigned length) {
    if (block->chars!=length) return false;
    for (unsigned i=0;i<length;++i)
        if (lower(le16(root+block->key+i*2))!=lower(name[i])) return false;
    return true;
}
static uint64_t query(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    const uint8_t *header=win_guest_input(guest,a[0],6);
    if (!header) { *error=BAD_ARGUMENT; return 0; }
    unsigned size=le16(header);
    const uint8_t *root=win_guest_input(guest,a[0],size);
    struct block block;
    uint8_t *answer=ptr(guest,a[2],guest->word), *units=ptr(guest,a[3],4);
    if (!root||!answer||!units||!block_at(root,size,0,&block)) { *error=BAD_ARGUMENT; return 0; }
    uint64_t path=a[1];
    if (!path) { *error=BAD_ARGUMENT; return 0; }
    for (unsigned components=0;components<16;++components) {
        uint16_t key[96];
        unsigned count=0;
        const uint8_t *ch=win_guest_input(guest,path,2);
        if (!ch||le16(ch)!='\\') { *error=BAD_ARGUMENT; return 0; }
        path+=2;
        while (count<sizeof(key)/sizeof(*key)) {
            ch=win_guest_input(guest,path,2);
            if (!ch) { *error=BAD_ARGUMENT; return 0; }
            unsigned value=le16(ch);
            if (!value||value=='\\') break;
            key[count++]=(uint16_t)value;
            path+=2;
        }
        if (!count&&components) return 0;
        if (count==sizeof(key)/sizeof(*key)) return 0;
        if (count) {
            bool found=false;
            for (unsigned start=block.next_child;start<block.end;) {
                struct block child;
                if (!block_at(root,block.end,start,&child)) break;
                if (key_match(root,&child,key,count)) { block=child; found=true; break; }
                start=(child.end+3)&~3u;
            }
            if (!found) return 0;
        }
        if (!le16(ch)) {
            store(answer,a[0]+block.value,guest->word);
            store(units,block.units,4);
            return 1;
        }
    }
    return 0;
}
unsigned win_version_import(const char *name) {
    if (eq(name,"GetFileVersionInfoSizeW")) return INFO_SIZE;
    if (eq(name,"GetFileVersionInfoW")) return INFO_READ;
    if (eq(name,"VerQueryValueW")) return INFO_QUERY;
    return 0;
}
unsigned win_version_arity(unsigned id) { return id==INFO_SIZE?2:4; }
uint64_t win_version_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==INFO_QUERY) return query(guest,a,error);
    char name[64];
    if (!filename(guest,a[0],name)) { *error=BAD_ARGUMENT; return 0; }
    unsigned index=0;
    const struct file *file;
    while ((file=disk_file_at(index))&&(disk_is_directory(index)||!same_file(file->name,name))) ++index;
    if (!file) { *error=MISSING_FILE; return 0; }
    uint32_t offset,length;
    if (!version_blob(index,&offset,&length)) { *error=MISSING_RESOURCE; return 0; }
    if (id==INFO_SIZE) {
        if (a[1]) {
            uint8_t *handle=ptr(guest,a[1],4);
            if (!handle) { *error=BAD_ARGUMENT; return 0; }
            store(handle,0,4);
        }
        return length;
    }
    if ((uint32_t)a[2]<length) { *error=SMALL_BUFFER; return 0; }
    uint8_t *out=ptr(guest,a[3],length);
    if (!out) { *error=BAD_ARGUMENT; return 0; }
    if (!disk_read_at(index,offset,out,length)) { *error=MISSING_RESOURCE; return 0; }
    return 1;
}
