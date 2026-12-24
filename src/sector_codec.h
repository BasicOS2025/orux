/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_SECTOR_CODEC_H
#define BASICOS_SECTOR_CODEC_H
#include "os.h"

enum { SECTOR_CODEC_BLOCK=512, SECTOR_CODEC_BYTES=128, SECTOR_CODEC_HASH=4096 };
struct sector_codec {
    uint16_t positions[SECTOR_CODEC_HASH];
    uint16_t stamps[SECTOR_CODEC_HASH];
    uint16_t generation;
};

static inline unsigned sector_codec_hash(const uint8_t *p){
    return ((unsigned)p[0]*251u+(unsigned)p[1]*31u+p[2])&(SECTOR_CODEC_HASH-1);
}

static inline size_t sector_codec_pack(struct sector_codec *codec,const uint8_t in[SECTOR_CODEC_BLOCK],
                                       uint8_t out[SECTOR_CODEC_BYTES]){
    /* Old encoder cleared 8 KiB for each 512-byte sector. Epoch-tagged hash
       entries have identical lookup semantics without the repeated wipe. */
    if(!++codec->generation){
        memset(codec->stamps,0,sizeof(codec->stamps));
        codec->generation=1;
    }
    const uint16_t generation=codec->generation;
    size_t used=0,anchor=0;
    unsigned pos=0;
    while(pos+3<=SECTOR_CODEC_BLOCK){
        unsigned hash=sector_codec_hash(in+pos);
        unsigned previous=codec->stamps[hash]==generation?codec->positions[hash]:0;
        codec->positions[hash]=(uint16_t)(pos+1);codec->stamps[hash]=generation;
        if(!previous||pos+1-previous>4095||memcmp(in+pos,in+previous-1,3)){
            ++pos;
            /* Skipped bytes are irrevocable literals in this encoder. Even
               one literal token needs a byte, so this stream cannot fit. */
            if(pos-(unsigned)anchor>=SECTOR_CODEC_BYTES-used)return 0;
            continue;
        }
        unsigned literal=pos-(unsigned)anchor;
        while(literal){
            unsigned n=literal>128?128:literal;
            if(used>=SECTOR_CODEC_BYTES||n>SECTOR_CODEC_BYTES-used-1)return 0;
            out[used++]=(uint8_t)(n-1);
            memcpy(out+used,in+anchor,n);
            used+=n;anchor+=n;literal-=n;
        }
        unsigned length=3,source=previous-1;
        /* Stop at maximum encodable match length rather than scan an entire
           zero-filled sector and discard the excess length. */
        while(length<130&&pos+length<SECTOR_CODEC_BLOCK&&in[pos+length]==in[source+length])++length;
        if(used>SECTOR_CODEC_BYTES-3)return 0;
        out[used++]=(uint8_t)(0x80u|(length-3));
        unsigned distance=pos-source;
        out[used++]=(uint8_t)distance;out[used++]=(uint8_t)(distance>>8);
        unsigned end=pos+length;
        for(unsigned update=pos+1;update+3<=end&&update+3<=SECTOR_CODEC_BLOCK;++update){
            unsigned index=sector_codec_hash(in+update);
            codec->positions[index]=(uint16_t)(update+1);codec->stamps[index]=generation;
        }
        pos=end;anchor=pos;
    }
    while(anchor<SECTOR_CODEC_BLOCK){
        unsigned n=SECTOR_CODEC_BLOCK-(unsigned)anchor;
        if(n>128)n=128;
        if(used>=SECTOR_CODEC_BYTES||n>SECTOR_CODEC_BYTES-used-1)return 0;
        out[used++]=(uint8_t)(n-1);memcpy(out+used,in+anchor,n);
        used+=n;anchor+=n;
    }
    return used;
}

static inline bool sector_codec_unpack(const uint8_t *in,size_t length,uint8_t out[SECTOR_CODEC_BLOCK]){
    size_t ip=0,op=0;
    while(op<SECTOR_CODEC_BLOCK){
        if(ip>=length)return false;
        unsigned token=in[ip++];
        if(token&0x80){
            if(ip+2>length)return false;
            unsigned distance=in[ip]|(unsigned)in[ip+1]<<8;
            ip+=2;
            unsigned count=(token&0x7f)+3;
            if(!distance||distance>op||count>SECTOR_CODEC_BLOCK-op)return false;
            for(unsigned i=0;i<count;++i)out[op+i]=out[op+i-distance];
            op+=count;
        }else{
            unsigned count=token+1;
            if(count>length-ip||count>SECTOR_CODEC_BLOCK-op)return false;
            memcpy(out+op,in+ip,count);ip+=count;op+=count;
        }
    }
    return ip==length;
}
#endif
