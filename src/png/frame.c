/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "xz/xz_config.h"
#include "puff.h"

/* Ozone's non-interlaced 8-bit RGB / RGBA window snapshots. */
enum { PNG_COMPRESSED_LIMIT=4*1024*1024, PNG_FALLBACK_BYTES=256*1024 };
static uint8_t fallback[PNG_FALLBACK_BYTES];
static bool fallback_used;
static uint32_t be32(const uint8_t *p) {
    return __builtin_bswap32(le32(p));
}
static int distance(int a) { return a<0?-a:a; }
static unsigned paeth(int a,int b,int c) {
    int x=distance(b-c),y=distance(a-c),z=distance(a+b-2*c);
    return x<=y&&x<=z?a:y<=z?b:c;
}
bool png_present(const uint8_t *data,size_t length) {
    if (length<45||memcmp(data,"\211PNG\r\n\032\n",8)||be32(data+8)!=13||
        memcmp(data+12,"IHDR",4)||data[24]!=8||data[26]||data[27]||data[28]) return false;
    xz_crc32_init();
    if (xz_crc32(data+12,17,0)!=be32(data+29)) return false;
    unsigned w=be32(data+16),h=be32(data+20),channels=data[25]==6?4:data[25]==2?3:0;
    if (!channels||!w||!h||w>1024||h>768) return false;
    unsigned stride=w*channels+1;
    size_t n=0,pos=33;
    bool end=false;
    while (length-pos>=12) {
        uint32_t bytes=be32(data+pos);
        if (bytes>length-pos-12||xz_crc32(data+pos+4,bytes+4,0)!=be32(data+pos+8+bytes)) return false;
        if (!memcmp(data+pos+4,"IEND",4)) { end=!bytes; break; }
        if (!memcmp(data+pos+4,"IDAT",4)) {
            if (bytes>PNG_COMPRESSED_LIMIT-n) return false;
            n+=bytes;
        }
        pos+=12+bytes;
    }
    if(!end||n<7)return false;
    /* All chunks, size limits and CRCs have already been validated. Borrow
       exactly the required page-rounded workspace for this one decode,
       instead of pinning seven MiB even when the snapshot path is idle. */
    size_t raw=(size_t)stride*h,needed=(raw+n+4095u)&~(size_t)4095u;
    uint8_t *workspace=png_workspace_allocate(needed);
    bool local=false,ok=false;
    if(!workspace&&needed<=sizeof(fallback)&&!fallback_used){
        workspace=fallback;fallback_used=local=true;
    }
    if(!workspace)return false;
    uint8_t *scanlines=workspace,*compressed=workspace+raw;
    size_t copied=0;
    for(pos=33;length-pos>=12;){
        uint32_t bytes=be32(data+pos);
        if(bytes>length-pos-12)goto done;
        if(!memcmp(data+pos+4,"IEND",4))break;
        if(!memcmp(data+pos+4,"IDAT",4)){
            if(bytes>n-copied)goto done;
            memcpy(compressed+copied,data+pos+8,bytes);copied+=bytes;
        }
        pos+=12+bytes;
    }
    if(copied!=n||(compressed[0]&15)!=8||(compressed[1]&32)||
        ((unsigned)compressed[0]*256+compressed[1])%31)goto done;
    unsigned long out=raw,in=n-6;
    if (puff(scanlines,&out,compressed+2,&in)||out!=raw||in!=n-6)goto done;
    unsigned a=1,b=0;
    for (unsigned i=0;i<out;i++) {
        a=(a+scanlines[i])%65521;
        b=(b+a)%65521;
    }
    if ((b<<16|a)!=be32(compressed+n-4))goto done;
    for (unsigned y=0;y<h;y++) {
        uint8_t *row=scanlines+y*stride+1;
        unsigned filter=row[-1];
        if (filter>4)goto done;
        for (unsigned i=0;i<stride-1;i++) {
            unsigned left=i>=channels?row[i-channels]:0;
            unsigned above=y?(row-stride)[i]:0;
            unsigned corner=y&&i>=channels?(row-stride)[i-channels]:0;
            row[i]+=filter==1?left:filter==2?above:filter==3?(left+above)/2:
                    filter==4?paeth(left,above,corner):0;
        }
    }
    ui_guest_frame(scanlines+1,w,h,channels,stride);
    ok=true;
done:
    memset(workspace,0,needed);
    if(local)fallback_used=false;
    else png_workspace_release(workspace,needed);
    return ok;
}
