/* SPDX-License-Identifier: GPL-2.0-only */
/* Host decoder test with real zlib PNG chunks created by png-workspace.py. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern bool png_present(const uint8_t *,size_t);
static void *live;
static size_t live_size,peak;
static unsigned allocated,released,frames;
static bool refuse;
void *png_workspace_allocate(size_t n){
    assert(!live&&n&&!(n&4095));
    if(refuse)return NULL;
    live=malloc(n);assert(live);live_size=n;allocated++;if(n>peak)peak=n;
    memset(live,0xA5,n);return live;
}
void png_workspace_release(void *p,size_t n){
    assert(p==live&&n==live_size);
    for(size_t i=0;i<n;i++)assert(!((uint8_t*)p)[i]);
    free(p);live=NULL;live_size=0;released++;
}
void ui_guest_frame(const uint8_t *p,unsigned w,unsigned h,unsigned channels,unsigned stride){
    assert(channels==3||channels==4);assert(stride==w*channels+1);
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
        const uint8_t *q=p+y*stride+x*channels;
        for(unsigned c=0;c<channels;c++)assert(q[c]==(uint8_t)(x*13+y*7+c*31));
    }
    frames++;
}
static bool decode(const char *name){
    FILE *f=fopen(name,"rb");assert(f);
    assert(!fseek(f,0,SEEK_END));long length=ftell(f);assert(length>0);rewind(f);
    uint8_t *p=malloc((size_t)length);assert(p);assert(fread(p,1,length,f)==(size_t)length);fclose(f);
    bool result=png_present(p,(size_t)length);free(p);assert(!live);return result;
}
int main(int argc,char **argv){
    assert(argc==7);
    assert(decode(argv[1]));assert(decode(argv[2]));
    assert(!decode(argv[3]));assert(!decode(argv[4]));assert(!decode(argv[5]));assert(!decode(argv[6]));
    assert(allocated==released&&frames==2);
    /* Allocator exhaustion: small valid fallback, large safe refusal,
       then invalid fallback and another valid decode. */
    refuse=true;assert(decode(argv[1]));assert(!decode(argv[2]));assert(!decode(argv[5]));assert(decode(argv[1]));
    assert(allocated==released&&frames==4);
    refuse=false;assert(decode(argv[2]));assert(allocated==released&&frames==5);
    printf("BASICOS_PNG_WORKSPACE_OK frames=%u allocations=%u releases=%u peak=%zu\n",frames,allocated,released,peak);
}
