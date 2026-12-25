/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/wayland.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct orux_wl w;
static uint8_t wire[8192];
static size_t used;
static uint64_t token;static unsigned action,calls;
static bool emit(void *ctx,const uint8_t *p,size_t n){(void)ctx;assert(n<=sizeof wire-used);memcpy(wire+used,p,n);used+=n;return true;}
static bool fd(void *ctx){(void)ctx;return true;}
static bool act(void *ctx,uint64_t t,unsigned a){(void)ctx;token=t;action=a;calls++;return true;}
static void put(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));}
static uint32_t get(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static bool req(uint32_t id,unsigned op,const uint32_t *a,unsigned words){
    uint8_t p[128];unsigned n=8+words*4;put(p,id);put(p+4,n<<16|op);
    for(unsigned i=0;i<words;i++)put(p+8+4*i,a[i]);
    return orux_wl_feed(&w,p,n,NULL,0,emit,NULL,NULL);
}
static bool bind(unsigned name,const char *iface,unsigned id){
    uint8_t p[128]={0};unsigned sl=(unsigned)strlen(iface)+1,pad=(sl+3)&~3u,n=24+pad;
    put(p,2);put(p+4,n<<16);put(p+8,name);put(p+12,sl);memcpy(p+16,iface,sl);
    put(p+16+pad,1);put(p+20+pad,id);return orux_wl_feed(&w,p,n,NULL,0,emit,NULL,NULL);
}
static unsigned has(uint32_t id,unsigned op,uint32_t first){
    unsigned n=0;for(size_t i=0;i+8<=used;){
        unsigned bytes=get(wire+i+4)>>16;assert(bytes>=8&&i+bytes<=used);
        if(get(wire+i)==id&&(get(wire+i+4)&65535)==op&&(first==UINT32_MAX||(bytes>=12&&get(wire+i+8)==first)))n++;
        i+=bytes;
    }return n;
}
static struct orux_wl_object *handle(uint64_t t){
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w.objects[i].id>=0xff000000u&&w.objects[i].foreign_token==t)return &w.objects[i];
    return NULL;
}
int main(void){
    uint32_t reg=2;orux_wl_init(&w);assert(req(1,1,&reg,1));
    assert(!has(2,0,10));assert(!bind(10,"zwlr_foreign_toplevel_manager_v1",3));
    orux_wl_init(&w);used=0;orux_wl_seat_enable(&w,32,fd);orux_wl_foreign_enable(&w,act);
    assert(req(1,1,&reg,1)&&has(2,0,10));assert(bind(10,"zwlr_foreign_toplevel_manager_v1",3));
    assert(bind(4,"wl_output",4));assert(bind(6,"wl_seat",5));used=0;
    struct orux_wl_foreign_window list[2]={
        {.token=123,.title="A",.app_id="example.a",.state=ORUX_FOREIGN_ACTIVE,.visible=true},
        {.token=124,.title="B",.app_id="example.b",.state=0,.visible=true}};
    assert(orux_wl_foreign_sync(&w,list,2,emit,NULL));
    struct orux_wl_object *a=handle(123),*b=handle(124);assert(a&&b&&a!=b);
    uint32_t ai=a->id,bi=b->id,seat=5;
    assert(has(3,0,ai)&&has(3,0,bi)&&has(ai,2,4)&&has(ai,5,UINT32_MAX)&&has(bi,5,UINT32_MAX));
    assert(a->foreign_state==ORUX_FOREIGN_ACTIVE&&a->foreign_output==4&&!strcmp(a->app_id,"example.a"));
    assert(req(bi,4,&seat,1)&&token==124&&action==4);
    assert(req(bi,0,NULL,0)&&token==124&&action==0);
    assert(req(bi,2,NULL,0)&&token==124&&action==2);
    assert(req(bi,5,NULL,0)&&token==124&&action==5&&calls==4);
    used=0;list[0].visible=false;list[0].state=ORUX_FOREIGN_MIN;
    assert(orux_wl_foreign_sync(&w,list,1,emit,NULL));
    assert(has(ai,3,4)&&has(ai,4,4)&&has(ai,5,UINT32_MAX)&&has(bi,6,UINT32_MAX)&&b->foreign_closed);
    assert(req(bi,5,NULL,0)&&calls==4);used=0;
    assert(req(bi,7,NULL,0)&&!has(1,1,bi)&&!handle(124));
    assert(req(ai,7,NULL,0));used=0;
    assert(orux_wl_foreign_sync(&w,list,1,emit,NULL)&&!handle(123)&&!used);
    assert(req(3,0,NULL,0)&&has(3,1,UINT32_MAX));
    puts("WAYLAND_FOREIGN_REAL_STATE_PROTOCOL_OK");return 0;
}
