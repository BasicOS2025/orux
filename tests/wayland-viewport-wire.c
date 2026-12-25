/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/wayland.h"
#include "../src/ui_scale.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static struct orux_wl w;
static uint8_t pixels[64],events[8192];static unsigned used,frames,bytes_live;static bool deny_alloc,deny_frame;
static uint32_t rendered[4];static struct ui_scale_axis map[2];
static void put(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static void *alloc_snapshot(size_t n){if(deny_alloc)return NULL;void *p=malloc(n);if(p)bytes_live+=(unsigned)n;return p;}
static void free_snapshot(void *p,size_t n){assert(bytes_live>=n);bytes_live-=(unsigned)n;free(p);}
static bool keymap(void *c){(void)c;return true;}
static bool emit(void *c,const uint8_t *p,size_t n){(void)c;if(n>sizeof(events)-used)return false;memcpy(events+used,p,n);used+=(unsigned)n;return true;}
static void frame(void *c,const uint8_t *p,unsigned width,unsigned height,unsigned stride,unsigned x,unsigned y,unsigned dw,unsigned dh,bool layer,bool opaque){
    (void)c;(void)x;(void)y;(void)dw;(void)dh;(void)layer;
    if(!p)return;
    orux_wl_report_frame_result(&w,!deny_frame);
    if(deny_frame)return;
    ++frames;
    if(w.frame_cropped){const struct orux_vp_geometry *g=&w.frame_viewport;ui_scale_bgra_rect_cache(p,width,height,stride,opaque,g->x,g->y,g->width,g->height,rendered,2,2,map);}
    else ui_scale_bgra_cache(p,width,height,stride,opaque,rendered,2,2,map);
}
static bool req(unsigned obj,unsigned op,const uint32_t *args,unsigned n,const uint8_t *fd,size_t size){
    uint8_t data[128];put(data,obj);put(data+4,((8+n*4)<<16)|op);for(unsigned i=0;i<n;i++)put(data+8+i*4,args[i]);
    return orux_wl_feed(&w,data,8+n*4,fd,size,emit,frame,NULL);
}
static void bind(unsigned global,const char *iface,unsigned id){
    uint8_t data[64]={0};unsigned n=(unsigned)strlen(iface)+1,p=(n+3)&~3u,sz=24+p;
    put(data,2);put(data+4,sz<<16);put(data+8,global);put(data+12,n);memcpy(data+16,iface,n);put(data+16+p,1);put(data+20+p,id);
    assert(orux_wl_feed(&w,data,sz,0,0,emit,frame,NULL));
}
static uint32_t get(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static bool error_seen(unsigned object,unsigned code){for(unsigned i=0;i+8<=used;){unsigned n=get(events+i+4)>>16;if(n<8||i+n>used)return false;if(get(events+i)==1&&(get(events+i+4)&65535)==0&&n>=20&&get(events+i+8)==object&&get(events+i+12)==code)return true;i+=n;}return false;}
static bool pointer_motion(unsigned object,unsigned x,unsigned y){for(unsigned i=0;i+8<=used;){unsigned n=get(events+i+4)>>16;if(n<8||i+n>used)return false;if(get(events+i)==object&&(get(events+i+4)&65535)==2&&n==20&&get(events+i+12)==x&&get(events+i+16)==y)return true;i+=n;}return false;}
static void setup(void){
    deny_alloc=false;deny_frame=false;orux_wl_init(&w);orux_wl_viewport_enable(&w,alloc_snapshot,free_snapshot);used=frames=0;
    assert(req(1,1,(uint32_t[]){2},1,0,0));bind(1,"wl_compositor",3);bind(2,"wl_shm",4);bind(3,"xdg_wm_base",5);bind(11,"wp_viewporter",12);
    assert(req(3,0,(uint32_t[]){6},1,0,0));assert(req(5,2,(uint32_t[]){7,6},2,0,0));assert(req(7,1,(uint32_t[]){8},1,0,0));
    assert(req(6,6,0,0,0,0));assert(req(7,4,(uint32_t[]){w.serial},1,0,0));
    for(unsigned i=0;i<16;i++){pixels[i*4]=(uint8_t)(i*8);pixels[i*4+1]=0;pixels[i*4+2]=0;pixels[i*4+3]=255;}
    assert(req(4,0,(uint32_t[]){9,sizeof pixels},2,pixels,sizeof pixels));assert(req(9,0,(uint32_t[]){10,0,4,4,16,1},6,0,0));
}
int main(void){
    setup();assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(req(6,6,0,0,0,0));
    assert(frames==1&&bytes_live==64&&w.snapshot_bytes==64);
    /* A late viewport still sees retained pixels after release and destruction. */
    assert(req(10,0,0,0,0,0));memset(pixels,0,sizeof pixels);
    assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(req(13,1,(uint32_t[]){256,256,512,512},4,0,0));
    assert(req(13,2,(uint32_t[]){2,2},2,0,0));assert(frames==1);
    assert(req(6,6,0,0,0,0));assert(frames==2&&rendered[0]==0xff000028u&&rendered[3]==0xff000050u);
    assert(req(13,0,0,0,0,0));assert(frames==2);assert(req(6,6,0,0,0,0));assert(frames==3&&rendered[0]==0xff000014u);
    assert(req(6,1,(uint32_t[]){0,0,0},3,0,0));assert(req(6,6,0,0,0,0));assert(!bytes_live&&!w.snapshot_bytes);
    orux_wl_release_surfaces(&w);assert(!bytes_live);
    puts("WAYLAND_VIEWPORT_LATE_BIND_RETAINED_RELEASE_OK");
    setup();assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(req(13,1,(uint32_t[]){0,0,384,384},4,0,0));
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(!req(6,6,0,0,0,0)&&error_seen(13,1));orux_wl_release_surfaces(&w);assert(!bytes_live);
    setup();assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(!req(12,1,(uint32_t[]){14,6},2,0,0)&&error_seen(12,0));orux_wl_release_surfaces(&w);
    setup();assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(req(13,1,(uint32_t[]){0,0,512,512},4,0,0));
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(req(6,6,0,0,0,0));assert(bytes_live==64);orux_wl_release_surfaces(&w);assert(!bytes_live);
    puts("WAYLAND_VIEWPORT_INVALID_AND_CONNECTION_CLEANUP_OK");
    setup();bind(7,"wl_subcompositor",20);
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(req(6,6,0,0,0,0));
    assert(req(3,0,(uint32_t[]){21},1,0,0));assert(req(20,1,(uint32_t[]){22,21,6},3,0,0));
    assert(req(12,1,(uint32_t[]){23,21},2,0,0));assert(req(23,1,(uint32_t[]){0,0,512,512},4,0,0));
    assert(req(21,1,(uint32_t[]){10,0,0},3,0,0));assert(req(21,6,0,0,0,0));
    /* A setter after child.commit belongs to the next child commit. */
    assert(req(23,1,(uint32_t[]){512,512,512,512},4,0,0));assert(frames==1);
    assert(req(6,6,0,0,0,0));assert(frames==2&&rendered[0]==0xff000000u&&rendered[3]==0xff000028u);
    assert(req(21,6,0,0,0,0));assert(req(6,6,0,0,0,0));assert(frames==3&&rendered[0]==0xff000050u&&rendered[3]==0xff000078u);
    orux_wl_release_surfaces(&w);assert(!bytes_live);
    puts("WAYLAND_VIEWPORT_SYNC_PENDING_STATE_OK");
    setup();bind(7,"wl_subcompositor",20);
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(req(6,6,0,0,0,0));
    assert(req(3,0,(uint32_t[]){21},1,0,0));assert(req(20,1,(uint32_t[]){22,21,6},3,0,0));
    assert(req(12,1,(uint32_t[]){23,21},2,0,0));assert(req(23,1,(uint32_t[]){0,0,512,512},4,0,0));
    assert(req(21,1,(uint32_t[]){10,0,0},3,0,0));assert(req(21,6,0,0,0,0));
    assert(bytes_live==128&&frames==1);assert(req(10,0,0,0,0,0));
    for(unsigned i=0;i<16;i++){pixels[i*4]=255;pixels[i*4+1]=0;pixels[i*4+2]=0;pixels[i*4+3]=255;}
    assert(req(9,0,(uint32_t[]){11,0,4,4,16,1},6,0,0));assert(req(21,1,(uint32_t[]){11,0,0},3,0,0));
    /* Parent sees committed original, not destroyed proxy or pending blue. */
    assert(req(6,6,0,0,0,0));assert(frames==2&&rendered[0]==0xff000000u&&rendered[3]==0xff000028u);
    assert(req(21,6,0,0,0,0));assert(req(11,0,0,0,0,0));assert(req(6,6,0,0,0,0));
    assert(frames==3&&rendered[0]==0xff0000ffu&&rendered[3]==0xff0000ffu&&bytes_live==128);
    orux_wl_release_surfaces(&w);assert(!bytes_live);
    puts("WAYLAND_VIEWPORT_SYNC_BUFFER_LIFETIME_OK");
    setup();assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(req(13,1,(uint32_t[]){1024,0,256,256},4,0,0));
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(!req(6,6,0,0,0,0)&&error_seen(13,2));orux_wl_release_surfaces(&w);
    setup();assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(!req(13,2,(uint32_t[]){0,2},2,0,0)&&error_seen(13,0));orux_wl_release_surfaces(&w);
    setup();assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(req(6,0,0,0,0,0));
    assert(!req(13,2,(uint32_t[]){2,2},2,0,0)&&error_seen(13,3));orux_wl_release_surfaces(&w);
    setup();deny_alloc=true;assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(!req(6,6,0,0,0,0)&&error_seen(1,2));assert(!bytes_live);
    puts("WAYLAND_VIEWPORT_PROTOCOL_ERRORS_AND_OOM_OK");
    setup();orux_wl_seat_enable(&w,32,keymap);bind(6,"wl_seat",30);assert(req(30,0,(uint32_t[]){31},1,0,0));
    assert(req(12,1,(uint32_t[]){13,6},2,0,0));assert(req(13,2,(uint32_t[]){2,2},2,0,0));
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(req(6,6,0,0,0,0));
    assert(orux_wl_pointer_surface(&w,6,400,300,true,0,123,emit,NULL)&&pointer_motion(31,256,256));
    orux_wl_release_surfaces(&w);assert(!bytes_live);
    puts("WAYLAND_VIEWPORT_POINTER_SCALE_OK");
    setup();orux_wl_require_frame_result(&w,true);deny_frame=true;
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(!req(6,6,0,0,0,0)&&error_seen(1,2)&&frames==0);
    bool mapped=false;for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w.objects[i].id==6)mapped=w.objects[i].mapped;
    assert(!mapped);orux_wl_release_surfaces(&w);assert(!bytes_live);
    setup();orux_wl_require_frame_result(&w,true);
    assert(req(6,1,(uint32_t[]){10,0,0},3,0,0));assert(req(6,6,0,0,0,0)&&frames==1);
    orux_wl_release_surfaces(&w);assert(!bytes_live);
    puts("WAYLAND_ACTUAL_BACKING_RESULT_OK");
}
