/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/wayland.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct orux_wl w;
static uint8_t pixels[128],other[128];
static void put(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));}
static bool emit(void *ctx,const uint8_t *p,size_t n){(void)ctx;(void)p;(void)n;return true;}
static bool req(uint32_t obj,unsigned op,const uint32_t *args,unsigned words,const uint8_t *fd,size_t size){
    uint8_t p[128];unsigned n=8+words*4;put(p,obj);put(p+4,n<<16|op);
    for(unsigned i=0;i<words;i++)put(p+8+4*i,args[i]);
    return orux_wl_feed(&w,p,n,fd,size,emit,NULL,NULL);
}
static struct orux_wl_object *obj(unsigned id){
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w.objects[i].id==id)return &w.objects[i];
    return NULL;
}
int main(void){
    orux_wl_init(&w);uint32_t reg[]={2};assert(req(1,1,reg,1,NULL,0));
    uint8_t bind[36]={0};put(bind,2);put(bind+4,36u<<16);put(bind+8,2);put(bind+12,7);
    memcpy(bind+16,"wl_shm",7);put(bind+24,1);put(bind+28,3);
    /* Registry bind is 24 + padded interface string length. */
    put(bind+4,32u<<16);assert(orux_wl_feed(&w,bind,32,NULL,0,emit,NULL,NULL));
    uint32_t pool[]={4,64};assert(req(3,0,pool,2,pixels,64));
    assert(obj(4)->capacity==64&&obj(4)->backing_capacity==64);
    orux_wl_grow_shm(&w,other,128);assert(obj(4)->backing_capacity==64);
    orux_wl_grow_shm(&w,pixels,128);assert(obj(4)->backing_capacity==128&&obj(4)->capacity==64);
    uint32_t resize[]={128};assert(req(4,2,resize,1,NULL,0)&&obj(4)->capacity==128);
    uint32_t buffer[]={5,64,4,4,16,0};assert(req(4,0,buffer,6,NULL,0));
    assert(obj(5)->pixels==pixels+64&&obj(5)->capacity==64);
    uint32_t bad[]={129};assert(!req(4,2,bad,1,NULL,0));
    puts("WAYLAND_SHM_GROW_BOUNDS_OK");return 0;
}
