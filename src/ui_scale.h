/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_UI_SCALE_H
#define BASICOS_UI_SCALE_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

struct ui_scale_axis { unsigned lo,hi,weight; };

/* Match compositor's existing ceil-rounded logical hit rectangle. */
static inline unsigned ui_scaled_edge(unsigned edge,unsigned output,unsigned logical){
    return (edge*output+logical-1)/logical;
}

/* A pixel-center sample in 8.8 fixed point, with edge clamping.
   Caller limits both source and destination to <=4096 pixels per axis. */
static inline struct ui_scale_axis ui_scale_sample_axis(unsigned pixel,unsigned source,unsigned target){
    unsigned center=((2u*pixel+1u)*source*128u)/target;
    unsigned end=(source-1u)*256u;
    unsigned q=center>128u?center-128u:0;
    if(q>=end)return (struct ui_scale_axis){source-1u,source-1u,0};
    return (struct ui_scale_axis){q>>8,(q>>8)+1u,q&255u};
}

/* Packed ARGB interpolation in premultiplied-alpha space.
   Each two-channel lane is kept below 65536 including rounding. */
static inline uint32_t ui_mix_premul(uint32_t a,uint32_t b,unsigned t){
    unsigned inv=256u-t;
    uint32_t rb=(((a&0xff00ffu)*inv+(b&0xff00ffu)*t+0x00800080u)>>8)&0xff00ffu;
    uint32_t ag=(((((a>>8)&0xff00ffu)*inv+((b>>8)&0xff00ffu)*t+0x00800080u)>>8)&0xff00ffu)<<8;
    return rb|ag;
}
static inline uint32_t ui_bgra_pixel(const uint8_t *p,bool opaque){
    return ((uint32_t)(opaque?255:p[3])<<24)|((uint32_t)p[2]<<16)|((uint32_t)p[1]<<8)|p[0];
}

/* Filter once into compositor's physical-size layer storage, not on every
   pointer movement or screen composition. xmap is supplied by caller. */
static inline bool ui_scale_bgra_cache(const uint8_t *src,unsigned sw,unsigned sh,unsigned stride,bool opaque,
                                        uint32_t *dst,unsigned dw,unsigned dh,struct ui_scale_axis *xmap){
    bool changed=false;
    if(sw==dw&&sh==dh){
        for(unsigned y=0;y<dh;y++)for(unsigned x=0;x<dw;x++){
            uint32_t color=ui_bgra_pixel(src+(size_t)y*stride+x*4u,opaque);
            if(dst[y*dw+x]!=color){dst[y*dw+x]=color;changed=true;}
        }
        return changed;
    }
    for(unsigned x=0;x<dw;x++)xmap[x]=ui_scale_sample_axis(x,sw,dw);
    for(unsigned y=0;y<dh;y++){
        struct ui_scale_axis sy=ui_scale_sample_axis(y,sh,dh);
        const uint8_t *top=src+(size_t)sy.lo*stride,*bottom=src+(size_t)sy.hi*stride;
        for(unsigned x=0;x<dw;x++){
            struct ui_scale_axis sx=xmap[x];
            uint32_t a=ui_bgra_pixel(top+sx.lo*4u,opaque);
            uint32_t b=ui_bgra_pixel(top+sx.hi*4u,opaque);
            uint32_t c=ui_bgra_pixel(bottom+sx.lo*4u,opaque);
            uint32_t d=ui_bgra_pixel(bottom+sx.hi*4u,opaque);
            uint32_t color=ui_mix_premul(ui_mix_premul(a,b,sx.weight),ui_mix_premul(c,d,sx.weight),sy.weight);
            if(dst[y*dw+x]!=color){dst[y*dw+x]=color;changed=true;}
        }
    }
    return changed;
}
#endif
