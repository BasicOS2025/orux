/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_nls.h"

static const uint16_t oem_high[128]={
    0xc7,0xfc,0xe9,0xe2,0xe4,0xe0,0xe5,0xe7,
    0xea,0xeb,0xe8,0xef,0xee,0xec,0xc4,0xc5,
    0xc9,0xe6,0xc6,0xf4,0xf6,0xf2,0xfb,0xf9,
    0xff,0xd6,0xdc,0xa2,0xa3,0xa5,0x20a7,0x192,
    0xe1,0xed,0xf3,0xfa,0xf1,0xd1,0xaa,0xba,
    0xbf,0x2310,0xac,0xbd,0xbc,0xa1,0xab,0xbb,
    0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,
    0x2555,0x2563,0x2551,0x2557,0x255d,0x255c,0x255b,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x255e,0x255f,
    0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x2567,
    0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256b,
    0x256a,0x2518,0x250c,0x2588,0x2584,0x258c,0x2590,0x2580,
    0x3b1,0xdf,0x393,0x3c0,0x3a3,0x3c3,0xb5,0x3c4,
    0x3a6,0x398,0x3a9,0x3b4,0x221e,0x3c6,0x3b5,0x2229,
    0x2261,0xb1,0x2265,0x2264,0x2320,0x2321,0xf7,0x2248,
    0xb0,0x2219,0xb7,0x221a,0x207f,0xb2,0x25a0,0xa0,
};
static unsigned resolve_cp(unsigned cp) {
    if (!cp||cp==3) return 1252;
    if (cp==1) return 437;
    return cp==1252||cp==437||cp==65001?cp:0;
}
static unsigned failure(uint32_t *error,unsigned code) {
    *error=code;
    return 0;
}
unsigned win_cp_info(const struct win_guest *g,unsigned cp,uint64_t address,uint32_t *error) {
    cp=resolve_cp(cp);
    uint8_t *out=address?g->memory(g->context,address,20):NULL;
    if (!out||!cp) return failure(error,87);
    memset(out,0,20);
    out[0]=cp==65001?4:1;
    out[4]='?';
    return 1;
}
static unsigned read_utf8(const uint8_t *p,unsigned n,unsigned *used) {
    unsigned lead=p[0];
    *used=1;
    if (lead<128) return lead;
    if (lead<194||lead>244) return UINT32_MAX;
    unsigned len=lead<224?2:lead<240?3:4;
    unsigned value=lead&(127u>>len);
    for (unsigned i=1;i<len;i++) {
        if (i>=n||(p[i]&192)!=128) return UINT32_MAX;
        if (i==1&&((lead==224&&p[i]<160)||(lead==237&&p[i]>=160)||
                  (lead==240&&p[i]<144)||(lead==244&&p[i]>=144))) return UINT32_MAX;
        value=(value<<6)|(p[i]&63);
        ++*used;
    }
    return value;
}
static unsigned read_utf16(const uint8_t *p,unsigned n,unsigned *used) {
    unsigned c=le16(p);
    *used=1;
    if (c<0xd800||c>0xdfff) return c;
    if (c>=0xdc00||n<2) return UINT32_MAX;
    unsigned low=le16(p+2);
    if (low<0xdc00||low>0xdfff) return UINT32_MAX;
    *used=2;
    return 0x10000+((c-0xd800)<<10)+(low-0xdc00);
}
static unsigned encode_utf8(unsigned c,uint8_t *buf) {
    if (c<128) { buf[0]=c; return 1; }
    unsigned n=c<2048?2:c<65536?3:4;
    for (unsigned i=n-1;i;i--) { buf[i]=128|(c&63); c>>=6; }
    buf[0]=(255u<<(8-n))|c;
    return n;
}
static unsigned single_byte(unsigned cp,unsigned c,unsigned fallback,bool *replaced) {
    if (c<128) return c;
    if (cp==437) {
        for (unsigned j=0;j<128;j++) if (oem_high[j]==c) return j+128;
    } else if (c<=65535) {
        unsigned b=win_ansi_encode(c);
        if (win_ansi_decode(b)==c) return b;
    }
    *replaced=true;
    return fallback;
}
unsigned win_convert_text(const struct win_guest *g,const uint64_t *a,bool to_wide,uint32_t *error) {
    unsigned cp=resolve_cp(a[0]),flags=a[1],step=to_wide?1:2;
    int32_t length=a[3],capacity=a[5];
    if (!cp||!a[2]||length==0||length< -1||capacity<0||
        (capacity&&(!a[4]||a[2]==a[4]))) return failure(error,87);
    if (flags&~(to_wide?(cp==65001?8u:9u):(cp==65001?128u:1024u))) return failure(error,1004);
    uint8_t fallback='?',*default_used=NULL;
    if (!to_wide) {
        if (cp==65001&&(a[6]||a[7])) return failure(error,87);
        if (a[6]) {
            const uint8_t *b=win_guest_input(g,a[6],1);
            if (!b) return failure(error,87);
            fallback=*b;
        }
        if (a[7]&&!(default_used=g->memory(g->context,a[7],4))) return failure(error,87);
    }
    unsigned n=length;
    if (length==-1) {
        n=0;
        for (;;) {
            if (n==INT32_MAX||a[2]>UINT64_MAX-(uint64_t)n*step) return failure(error,87);
            const uint8_t *u=win_guest_input(g,a[2]+(uint64_t)n*step,step);
            if (!u) return failure(error,87);
            ++n;
            if (!(to_wide?*u:le16(u))) break;
        }
    }
    const uint8_t *src=win_guest_input(g,a[2],(size_t)n*step);
    if (!src) return failure(error,87);
    uint8_t *out=NULL;
    bool replaced=false;
    for (;;) {
        unsigned count=0;
        for (unsigned i=0;i<n;) {
            unsigned c,used=1;
            if (!to_wide) c=read_utf16(src+2*i,n-i,&used);
            else if (cp==65001) c=read_utf8(src+i,n-i,&used);
            else if (cp==437) c=src[i]<128?src[i]:oem_high[src[i]-128];
            else c=win_ansi_decode(src[i]);
            i+=used;
            if (c==UINT32_MAX) {
                if (flags&(to_wide?8:128)) return failure(error,1113);
                c=0xfffd;
            }
            uint8_t buf[4];
            unsigned units=1;
            if (to_wide) {
                unsigned high=c;
                if (c>65535) {
                    c-=65536;
                    high=0xd800+(c>>10);
                    buf[2]=c; buf[3]=0xdc|((c>>8)&3);
                    units=2;
                }
                buf[0]=high; buf[1]=high>>8;
            } else if (cp==65001) units=encode_utf8(c,buf);
            else buf[0]=single_byte(cp,c,fallback,&replaced);
            if (count>INT32_MAX-units) return failure(error,122);
            if (out) memcpy(out+count*(3-step),buf,units*(3-step));
            count+=units;
        }
        if (out||!capacity) {
            if (default_used) { memset(default_used,0,4); *default_used=replaced; }
            return count;
        }
        if (count>(unsigned)capacity) return failure(error,122);
        size_t bytes=(size_t)count*(3-step);
        out=g->memory(g->context,a[4],bytes);
        if (!out) return failure(error,87);
        if ((uintptr_t)out>=(uintptr_t)src?(uintptr_t)out-(uintptr_t)src<(size_t)n*step:
            (uintptr_t)src-(uintptr_t)out<bytes) return failure(error,87);
    }
}

void win_print_wide(const uint8_t *src,unsigned count) {
    for (unsigned i=0;i<count;) {
        unsigned used,c=read_utf16(src+2*i,count-i,&used);
        uint8_t bytes[4];
        unsigned n=encode_utf8(c==UINT32_MAX?0xfffd:c,bytes);
        printn(bytes,n);
        i+=used;
    }
}
