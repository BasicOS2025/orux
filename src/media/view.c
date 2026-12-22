/* SPDX-License-Identifier: GPL-2.0-only */
#include "view.h"

static uint8_t *workspace;
static size_t used,capacity;
static void *allocate(size_t bytes) {
    if (bytes>SIZE_MAX-15) return NULL;
    bytes=(bytes+15)&~(size_t)15;
    if (bytes>capacity-used) return NULL;
    used+=bytes;
    return workspace+used-bytes;
}
static void *grow(void *old,size_t n,size_t bytes) {
    void *next=allocate(bytes);
    if (next&&old) memcpy(next,old,n<bytes?n:bytes);
    return next;
}
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_MAX_DIMENSIONS 16384
#define STBI_ASSERT(x) ((void)0)
#define STBI_MALLOC(n) allocate(n)
#define STBI_REALLOC_SIZED(p,n,b) grow(p,n,b)
#define STBI_FREE(p) ((void)(p))
#define STB_IMAGE_IMPLEMENTATION
#define SHRT_MAX INT16_MAX
#define SHRT_MIN INT16_MIN
#define INT_MAX INT32_MAX
#define INT_MIN INT32_MIN
#define UINT_MAX UINT32_MAX
static int abs(int n) { return n==INT_MIN?INT_MAX:n<0?-n:n; }
#include "stb_image.h"

static media_reader reader;
static unsigned item;
static size_t pos,stop,begin;
static uint8_t *pixels;
static int w,h;
static uint64_t next,interval;
static bool video,paused;
static uint64_t ticks(void) {
    uint32_t lo,hi;
    __asm__ volatile("rdtsc":"=a"(lo),"=d"(hi));
    return (uint64_t)hi<<32|lo;
}
const char *media_type(const char *name) {
    const char *ext=NULL;
    while (*name) { if (*name=='.') ext=name+1; ++name; }
    if (!ext||strlen(ext)>4) return NULL;
    char lower[5]={0};
    for (unsigned i=0;ext[i];i++) lower[i]=ext[i]>='A'&&ext[i]<='Z'?ext[i]+32:ext[i];
    if (eq(lower,"avi")) return "AVI";
    if (eq(lower,"jpg")||eq(lower,"jpeg")) return "JPEG";
    if (eq(lower,"png")) return "PNG";
    if (eq(lower,"bmp")) return "BMP";
    return NULL;
}
static bool decode(size_t off,size_t bytes) {
    used=0;
    if (!bytes||bytes>INT_MAX) return false;
    uint8_t *data=allocate(bytes);
    if (!data||!reader(item,off,data,bytes)) return false;
    int channels;
    pixels=stbi_load_from_memory(data,(int)bytes,&w,&h,&channels,3);
    return pixels&&w>0&&h>0;
}
/* RIFF AVI: traverse the headers and movi list, skipping audio and padding. */
static bool frame(void) {
    while (stop-pos>=8) {
        uint8_t header[12];
        if (!reader(item,pos,header,8)) return false;
        size_t size=le32(header+4);
        pos+=8;
        if (size>stop-pos||(size&1)>stop-pos-size) return false;
        if (!memcmp(header,"LIST",4)) {
            if (size<4||!reader(item,pos,header+8,4)) return false;
            if (!memcmp(header+8,"movi",4)) { stop=pos+size; begin=pos+4; }
            if (begin||!memcmp(header+8,"hdrl",4)) { pos+=4; continue; }
        } else if (!memcmp(header,"avih",4)&&size>=4) {
            if (!reader(item,pos,header+8,4)) return false;
            unsigned us=le32(header+8);
            if (us>=1000&&us<=1000000) interval=us;
        } else if (begin&&header[2]=='d'&&(header[3]=='c'||header[3]=='b')&&size) {
            size_t start=pos;
            pos+=size+(size&1);
            return decode(start,size);
        }
        pos+=size+(size&1);
    }
    return false;
}
bool media_open(media_reader read,unsigned index,size_t length) {
    media_close();
    workspace=package_workspace(&capacity);
    reader=read; item=index;
    uint8_t header[12];
    if (!workspace||length<12||!reader(item,0,header,12)) return false;
    if (memcmp(header,"RIFF",4)||memcmp(header+8,"AVI ",4)) return decode(0,length);
    stop=length; begin=0; pos=12; interval=40000;
    if (!frame()) return false;
    uint64_t t=ticks();
    hardware_delay(10);
    interval*=((uint32_t)(ticks()-t)/10000u);
    video=true; paused=false; next=ticks()+interval;
    return true;
}
void media_close(void) { video=false; pixels=NULL; }
bool media_video(void) { return video; }
void media_toggle(void) { paused=!paused; next=ticks(); }
bool media_tick(void) {
    if (!video||paused||ticks()<next) return false;
    next=ticks()+interval;
    if (stop-pos<8) pos=begin;
    if (!frame()) { paused=true; pos=begin; }
    return true;
}
void media_draw(uint32_t *dst,unsigned pitch,unsigned width,unsigned height) {
    if (!pixels||w<=0||h<=0) return;
    unsigned dw=width,dh=width*h/w;
    if (dh>height) { dh=height; dw=height*w/h; }
    if (!dw||!dh) return;
    dst+=pitch*((height-dh)/2)+(width-dw)/2;
    for (unsigned y=0;y<dh;y++)
        for (unsigned x=0;x<dw;x++) {
            uint8_t *p=pixels+3*((y*h/dh)*w+x*w/dw);
            dst[y*pitch+x]=(p[0]<<16)|(p[1]<<8)|p[2];
        }
}
