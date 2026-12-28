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

/* Preserve the ordinary toplevel's original nearest-neighbor sampling.
   Hoist the horizontal source indices out of the row loop, and load the
   four-byte pixel as a packed word on little-endian targets.  Unlike the
   fractional viewport path this must not introduce filtering or alter alpha.
   A newly allocated frame is written unconditionally, as before. */
static inline uint32_t ui_nearest_bgra_pixel(const uint8_t *p,bool opaque){
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__
    uint32_t value;__builtin_memcpy(&value,p,sizeof value);
    return opaque?value|UINT32_C(0xff000000):value;
#else
    return ui_bgra_pixel(p,opaque);
#endif
}
static inline bool ui_scale_bgra_nearest_cache(const uint8_t *src,unsigned sw,unsigned sh,unsigned stride,bool opaque,
        uint32_t *dst,unsigned dw,unsigned dh,struct ui_scale_axis *xmap,bool force){
    if(!src||!dst||!xmap||!sw||!sh||!dw||!dh||sw>4096||sh>4096||dw>4096||dh>4096||stride<sw*4u)return false;
    bool changed=false;
    if(sw!=dw)for(unsigned x=0;x<dw;x++)xmap[x].lo=x*sw/dw;
    for(unsigned y=0;y<dh;y++){
        const uint8_t *row=src+(size_t)(y*sh/dh)*stride;
        uint32_t *out=dst+(size_t)y*dw;
        if(sw==dw){
            for(unsigned x=0;x<dw;x++){
                uint32_t v=ui_nearest_bgra_pixel(row+x*4u,opaque);
                if(force||out[x]!=v){out[x]=v;changed=true;}
            }
        }else{
            for(unsigned x=0;x<dw;x++){
                uint32_t v=ui_nearest_bgra_pixel(row+xmap[x].lo*4u,opaque);
                if(force||out[x]!=v){out[x]=v;changed=true;}
            }
        }
    }
    return changed;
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
/* A source rectangle in 24.8 buffer coordinates. Sample pixel centers
   directly rather than round fractional edges or create a second scaled
   image. Clamp at the actual buffer edge, not an unvalidated client rect. */
static inline struct ui_scale_axis ui_scale_rect_axis(unsigned pixel,unsigned source,unsigned target,
                                                      uint32_t origin,uint32_t span){
    uint64_t center=(uint64_t)origin+((uint64_t)(2u*pixel+1u)*span)/(2u*target);
    /* Clamp filter taps to source-rectangle pixel centers. For a narrow
       fractional rectangle, sample its center rather than bleed adjacent
       content outside an integer crop. */
    uint32_t margin=span<256u?span/2u:128u;
    uint64_t first=(uint64_t)origin+margin,last=(uint64_t)origin+span-margin;
    if(center<first)center=first;
    if(center>last)center=last;
    uint64_t end=(uint64_t)(source-1u)*256u;
    uint64_t q=center>128u?center-128u:0;
    if(q>=end)return (struct ui_scale_axis){source-1u,source-1u,0};
    return (struct ui_scale_axis){(unsigned)(q>>8),(unsigned)(q>>8)+1u,(unsigned)(q&255u)};
}
static inline bool ui_scale_bgra_rect_cache(const uint8_t *src,unsigned sw,unsigned sh,unsigned stride,bool opaque,
        uint32_t sx,uint32_t sy,uint32_t s_width,uint32_t s_height,uint32_t *dst,unsigned dw,unsigned dh,
        struct ui_scale_axis *xmap){
    if(!src||!dst||!xmap||!sw||!sh||!dw||!dh||sw>4096||sh>4096||dw>4096||dh>4096||stride<sw*4u||
       !s_width||!s_height||(uint64_t)sx+s_width>(uint64_t)sw*256u||(uint64_t)sy+s_height>(uint64_t)sh*256u)return false;
    if(!sx&&!sy&&s_width==sw*256u&&s_height==sh*256u)
        return ui_scale_bgra_cache(src,sw,sh,stride,opaque,dst,dw,dh,xmap);
    bool changed=false;
    for(unsigned x=0;x<dw;x++)xmap[x]=ui_scale_rect_axis(x,sw,dw,sx,s_width);
    for(unsigned y=0;y<dh;y++){
        struct ui_scale_axis ay=ui_scale_rect_axis(y,sh,dh,sy,s_height);
        const uint8_t *top=src+(size_t)ay.lo*stride,*bottom=src+(size_t)ay.hi*stride;
        for(unsigned x=0;x<dw;x++){
            struct ui_scale_axis ax=xmap[x];
            uint32_t a=ui_bgra_pixel(top+ax.lo*4u,opaque),b=ui_bgra_pixel(top+ax.hi*4u,opaque);
            uint32_t c=ui_bgra_pixel(bottom+ax.lo*4u,opaque),d=ui_bgra_pixel(bottom+ax.hi*4u,opaque);
            uint32_t color=ui_mix_premul(ui_mix_premul(a,b,ax.weight),ui_mix_premul(c,d,ax.weight),ay.weight);
            if(dst[y*dw+x]!=color){dst[y*dw+x]=color;changed=true;}
        }
    }
    return changed;
}
#endif
