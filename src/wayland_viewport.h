/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_WAYLAND_VIEWPORT_H
#define BASICOS_WAYLAND_VIEWPORT_H
#include <stdbool.h>
#include <stdint.h>

/* wp_viewporter source coordinates are 24.8 fixed point in surface
   coordinates (after buffer transform and scale). BasicOS currently only
   accepts the normal buffer transformation. Keep pending and committed
   instances separate in the Wayland surface; a request does not repaint. */
struct orux_vp_state {
    int32_t x,y,width,height,dest_width,dest_height;
    bool source_set,dest_set;
};
struct orux_vp_geometry {
    uint32_t x,y,width,height; /* 24.8 coordinates in the original buffer */
    unsigned logical_width,logical_height;
};
enum orux_vp_result { ORUX_VP_OK,ORUX_VP_BAD_VALUE,ORUX_VP_BAD_SIZE,ORUX_VP_OUT_OF_BUFFER };
static inline bool orux_vp_source(struct orux_vp_state *s,int32_t x,int32_t y,int32_t width,int32_t height){
    if(x==-256&&y==-256&&width==-256&&height==-256){s->source_set=false;return true;}
    if(x<0||y<0||width<=0||height<=0)return false;
    s->x=x;s->y=y;s->width=width;s->height=height;s->source_set=true;return true;
}
static inline bool orux_vp_destination(struct orux_vp_state *s,int32_t width,int32_t height){
    if(width==-1&&height==-1){s->dest_set=false;return true;}
    if(width<=0||height<=0)return false;
    s->dest_width=width;s->dest_height=height;s->dest_set=true;return true;
}
static inline enum orux_vp_result orux_vp_resolve(const struct orux_vp_state *s,unsigned bw,unsigned bh,unsigned scale,struct orux_vp_geometry *out){
    if(!bw||!bh||bw>4096||bh>4096||!scale||scale>4)return ORUX_VP_BAD_VALUE;
    uint64_t x=0,y=0,width=(uint64_t)bw*256,height=(uint64_t)bh*256;
    if(s->source_set){
        if(s->x<0||s->y<0||s->width<=0||s->height<=0)return ORUX_VP_BAD_VALUE;
        x=(uint64_t)s->x*scale;y=(uint64_t)s->y*scale;
        width=(uint64_t)s->width*scale;height=(uint64_t)s->height*scale;
        if(x+width>(uint64_t)bw*256||y+height>(uint64_t)bh*256)return ORUX_VP_OUT_OF_BUFFER;
    }
    unsigned dw,dh;
    if(s->dest_set){
        if(s->dest_width<=0||s->dest_height<=0)return ORUX_VP_BAD_VALUE;
        dw=(unsigned)s->dest_width;dh=(unsigned)s->dest_height;
    }else{
        unsigned unit=256*scale;
        if(width%unit||height%unit)return ORUX_VP_BAD_SIZE;
        dw=(unsigned)(width/unit);dh=(unsigned)(height/unit);
    }
    if(!dw||!dh)return ORUX_VP_BAD_SIZE;
    *out=(struct orux_vp_geometry){(uint32_t)x,(uint32_t)y,(uint32_t)width,(uint32_t)height,dw,dh};
    return ORUX_VP_OK;
}
#endif
