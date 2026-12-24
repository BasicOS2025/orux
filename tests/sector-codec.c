/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/sector_codec.h"
#include <assert.h>
#include <stdio.h>
#include <time.h>
static uint16_t reference_hash[SECTOR_CODEC_HASH];
static unsigned reference_sector_hash(const uint8_t *p) {
    return ((unsigned)p[0]*251u+(unsigned)p[1]*31u+p[2])&(SECTOR_CODEC_HASH-1);
}
static size_t reference_sector_pack(const uint8_t in[SECTOR_CODEC_BLOCK],uint8_t out[SECTOR_CODEC_BYTES]) {
    memset(reference_hash,0,sizeof(reference_hash));
    size_t used=0,anchor=0;
    unsigned pos=0;
    while (pos+3<=SECTOR_CODEC_BLOCK) {
        unsigned hash=reference_sector_hash(in+pos),previous=reference_hash[hash];
        reference_hash[hash]=(uint16_t)(pos+1);
        if (!previous||pos+3>SECTOR_CODEC_BLOCK||pos+1-previous>4095||
            memcmp(in+pos,in+previous-1,3)) { ++pos; continue; }
        unsigned literal=pos-(unsigned)anchor;
        while (literal) {
            unsigned n=literal>128?128:literal;
            if (used>=SECTOR_CODEC_BYTES||n>SECTOR_CODEC_BYTES-used-1) return 0;
            out[used++]=(uint8_t)(n-1);
            memcpy(out+used,in+anchor,n);
            used+=n; anchor+=n; literal-=n;
        }
        unsigned length=3,source=previous-1;
        while (pos+length<SECTOR_CODEC_BLOCK&&in[pos+length]==in[source+length]) ++length;
        if (length>130) length=130;
        if (used>SECTOR_CODEC_BYTES-3) return 0;
        out[used++]=(uint8_t)(0x80u|(length-3));
        unsigned distance=pos-source;
        out[used++]=(uint8_t)distance;
        out[used++]=(uint8_t)(distance>>8);
        unsigned end=pos+length;
        for (unsigned update=pos+1;update+3<=end&&update+3<=SECTOR_CODEC_BLOCK;++update)
            reference_hash[reference_sector_hash(in+update)]=(uint16_t)(update+1);
        pos=end;
        anchor=pos;
    }
    while (anchor<SECTOR_CODEC_BLOCK) {
        unsigned n=SECTOR_CODEC_BLOCK-(unsigned)anchor;
        if (n>128) n=128;
        if (used>=SECTOR_CODEC_BYTES||n>SECTOR_CODEC_BYTES-used-1) return 0;
        out[used++]=(uint8_t)(n-1);
        memcpy(out+used,in+anchor,n);
        used+=n; anchor+=n;
    }
    return used;
}

/* Compare byte-for-byte against pre-optimization encoder; successful streams
   must remain bit-identical and decode without data loss. */
static uint32_t rng=0x9e3779b9u;
static uint8_t next_byte(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return (uint8_t)rng;}
int main(void){
    static struct sector_codec codec;
    uint8_t in[SECTOR_CODEC_BLOCK],before[SECTOR_CODEC_BYTES],after[SECTOR_CODEC_BYTES],decoded[SECTOR_CODEC_BLOCK];
    unsigned packed=0,rejected=0;
    memset(in,0,sizeof(in));
    size_t a=reference_sector_pack(in,before),b=sector_codec_pack(&codec,in,after);
    assert(a>0&&a==b&&!memcmp(before,after,a));
    assert(sector_codec_unpack(after,b,decoded)&&!memcmp(decoded,in,sizeof(in)));
    /* Force generation rollover with poisoned old stamps. */
    codec.generation=UINT16_MAX;
    for(unsigned i=0;i<SECTOR_CODEC_HASH;i++){codec.stamps[i]=1;codec.positions[i]=511;}
    b=sector_codec_pack(&codec,in,after);
    assert(codec.generation==1&&a==b&&!memcmp(before,after,a));
    for(unsigned i=0;i<sizeof(in);i++)in[i]=(uint8_t)i;
    assert(reference_sector_pack(in,before)==0&&sector_codec_pack(&codec,in,after)==0);
    clock_t old_ticks=0,new_ticks=0;
    for(unsigned t=0;t<6000;t++){
        unsigned kind=t%6;
        for(unsigned i=0;i<sizeof(in);i++){
            if(kind==0)in[i]=0;
            else if(kind==1)in[i]=(uint8_t)(i%7);
            else if(kind==2)in[i]=next_byte();
            else if(kind==3)in[i]=i<64?next_byte():0;
            else if(kind==4)in[i]=(uint8_t)(next_byte()&7);
            else in[i]=i<32?next_byte():in[i%32];
        }
        clock_t start=clock();a=reference_sector_pack(in,before);old_ticks+=clock()-start;
        start=clock();b=sector_codec_pack(&codec,in,after);new_ticks+=clock()-start;
        assert(a==b);
        if(b){++packed;assert(!memcmp(before,after,b));assert(sector_codec_unpack(after,b,decoded)&&!memcmp(decoded,in,sizeof(in)));}
        else ++rejected;
    }
    uint8_t bad[]={0x80,0,0};assert(!sector_codec_unpack(bad,sizeof(bad),decoded));
    printf("SECTOR_CODEC_EXACT_OK packed=%u raw=%u reference_ticks=%ld optimized_ticks=%ld\n",packed,rejected,(long)old_ticks,(long)new_ticks);
    return 0;
}
