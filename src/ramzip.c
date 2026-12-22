/* SPDX-License-Identifier: GPL-2.0-only */
#include "ramzip.h"
/* PackBits-style literal/run encoding. Zero pages consume no pool space.
 * Records are compacted on replacement so fragmentation cannot leak capacity. */
struct record { uint32_t offset; uint16_t length; };
static struct record records[RAMZIP_PAGES];
static uint8_t pool[RAMZIP_POOL], page[RAMZIP_PAGE], encoded[RAMZIP_PAGE];
static unsigned used;

static void copy_bytes(uint8_t *out,const uint8_t *in,size_t len) {
    while (len--) *out++=*in++;
}
static void zero_bytes(uint8_t *out,size_t len) {
    while (len--) *out++=0;
}
static unsigned run_length(const uint8_t *p,unsigned left) {
    unsigned n=1;
    while (n<left&&n<128&&p[n]==p[0]) ++n;
    return n;
}
static unsigned encode(const uint8_t *p,uint8_t *out) {
    unsigned pos=0,n=0;
    while (pos<RAMZIP_PAGE) {
        unsigned run=run_length(p+pos,RAMZIP_PAGE-pos);
        if (run>=3) {
            if (n>RAMZIP_PAGE-2) return RAMZIP_PAGE;
            out[n++]=(uint8_t)(0x80|(run-1)); out[n++]=p[pos]; pos+=run;
        } else {
            unsigned begin=pos++;
            while (pos<RAMZIP_PAGE&&pos-begin<128&&run_length(p+pos,RAMZIP_PAGE-pos)<3) ++pos;
            unsigned count=pos-begin;
            if (n>RAMZIP_PAGE-1-count) return RAMZIP_PAGE;
            out[n++]=(uint8_t)(count-1); copy_bytes(out+n,p+begin,count); n+=count;
        }
    }
    return n;
}
static bool decode(const struct record *r,uint8_t *out) {
    if (!r->length) { zero_bytes(out,RAMZIP_PAGE); return true; }
    const uint8_t *in=pool+r->offset;
    if (r->length==RAMZIP_PAGE) { copy_bytes(out,in,RAMZIP_PAGE); return true; }
    unsigned i=0,j=0;
    while (i<r->length) {
        unsigned tag=in[i++],amount=(tag&127)+1;
        if (amount>RAMZIP_PAGE-j) return false;
        if (tag&128) {
            if (i>=r->length) return false;
            uint8_t value=in[i++];
            while (amount--) out[j++]=value;
        } else {
            if (amount>r->length-i) return false;
            copy_bytes(out+j,in+i,amount); i+=amount; j+=amount;
        }
    }
    return j==RAMZIP_PAGE;
}
static bool store_page(unsigned index) {
    bool nonzero=false;
    for (unsigned i=0;i<RAMZIP_PAGE;i++) if (page[i]) { nonzero=true; break; }
    unsigned len=nonzero?encode(page,encoded):0;
    struct record *r=&records[index];
    unsigned old=r->length,start=r->offset;
    if (len>RAMZIP_POOL-used+old) return false; /* Fail atomically. */
    if (old) {
        copy_bytes(pool+start,pool+start+old,used-start-old);
        used-=old;
        for (unsigned i=0;i<RAMZIP_PAGES;i++)
            if (i!=index&&records[i].length&&records[i].offset>start) records[i].offset-=old;
    }
    r->offset=used; r->length=(uint16_t)len;
    if (len) copy_bytes(pool+used,len==RAMZIP_PAGE?page:encoded,len);
    used+=len;
    return true;
}
size_t ramzip_read(uint32_t offset,void *data,size_t length) {
    uint8_t *out=data; size_t done=0;
    while (length&&offset<RAMZIP_SIZE) {
        unsigned index=offset/RAMZIP_PAGE,within=offset%RAMZIP_PAGE;
        unsigned n=RAMZIP_PAGE-within;
        if (n>length) n=(unsigned)length;
        if (!decode(&records[index],page)) break;
        copy_bytes(out+done,page+within,n);
        offset+=n; length-=n; done+=n;
    }
    return done;
}
size_t ramzip_write(uint32_t offset,const void *data,size_t length) {
    const uint8_t *in=data; size_t done=0;
    while (length&&offset<RAMZIP_SIZE) {
        unsigned index=offset/RAMZIP_PAGE,within=offset%RAMZIP_PAGE;
        unsigned n=RAMZIP_PAGE-within;
        if (n>length) n=(unsigned)length;
        if (!decode(&records[index],page)) break;
        copy_bytes(page+within,in+done,n);
        if (!store_page(index)) break;
        offset+=n; length-=n; done+=n;
    }
    return done;
}
void ramzip_info(unsigned *pages,unsigned *bytes) {
    unsigned n=0;
    for (unsigned i=0;i<RAMZIP_PAGES;i++) n+=records[i].length!=0;
    if (pages) *pages=n;
    if (bytes) *bytes=used;
}
bool ramzip_selftest(void) {
    static uint8_t saved[RAMZIP_PAGE], test[RAMZIP_PAGE], result[RAMZIP_PAGE];
    /* Exercise the codec and restoration without modifying user-visible content. */
    for (unsigned i=0;i<RAMZIP_PAGE;i++) test[i]=(uint8_t)((i/64)&255);
    unsigned n=encode(test,encoded);
    if (!n||n>=RAMZIP_PAGE) return false;
    unsigned free=RAMZIP_POOL-used;
    if (free<n) return false;
    struct record scratch={used,(uint16_t)n};
    copy_bytes(saved,pool+used,n); copy_bytes(pool+used,encoded,n);
    bool ok=decode(&scratch,result);
    copy_bytes(pool+used,saved,n);
    for (unsigned i=0;i<RAMZIP_PAGE;i++) if (result[i]!=test[i]) ok=false;
    return ok;
}
