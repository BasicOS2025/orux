/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_SVGA2D_POLICY_H
#define BASICOS_SVGA2D_POLICY_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
enum { SVGA2D_FILL_CAP=1, SVGA2D_COPY_CAP=2, SVGA2D_FIFO_MIN=16, SVGA2D_FIFO_LIMIT=65536 };
/* Reset ID zero is observed on VirtualBox VMSVGA legacy profile.  Permit
 * negotiation only for an otherwise quiescent, exact verified virtual
 * SVGA II adapter and matching existing firmware scanout. */
static inline bool svga2d_reset_id_profile(uint32_t id,uint32_t enable,uint32_t config,uint32_t busy,
        uint32_t width,uint32_t height,uint32_t bpp,uint32_t io_size,uint32_t vr_base,uint32_t vr_size,
        uint32_t fifo_size,uint64_t fb_base,uint32_t fb_width,uint32_t fb_height,uint32_t fb_pitch){
    return id==0&&!enable&&!config&&!busy&&width==1024&&height==768&&bpp==32&&
           io_size==16&&vr_size==UINT32_C(0x10000000)&&fifo_size==UINT32_C(0x200000)&&
           fb_base==vr_base&&fb_width==width&&fb_height==height&&fb_pitch==width;
}
static inline bool svga2d_known_id(uint32_t id){return id>=UINT32_C(0x90000000)&&id<=UINT32_C(0x90000002);}
static inline bool svga2d_rect(unsigned width,unsigned height,unsigned x,unsigned y,unsigned w,unsigned h){
    return width&&height&&w&&h&&x<width&&y<height&&w<=width-x&&h<=height-y;
}
static inline bool svga2d_bar(uint32_t base,uint32_t size,uint32_t limit){
    return base>=UINT32_C(0xc0000000)&&size&&size<=limit&&!(size&(size-1))&&!(base&(size-1))&&
           (uint64_t)base+size<=UINT64_C(0x100000000);
}
static inline bool svga2d_io_bar(uint32_t base,uint32_t size){
    return base>=0x100&&size>=8&&size<=256&&!(size&(size-1))&&!(base&(size-1))&&base<=0x10000-size;
}
static inline bool svga2d_fifo_range(uint32_t min,uint32_t max,uint32_t next,uint32_t stop){
    return min==SVGA2D_FIFO_MIN&&max<=SVGA2D_FIFO_LIMIT&&max>=min+10240&&!(max&3)&&
           next>=min&&next<max&&stop>=min&&stop<max&&!((next|stop)&3);
}
static inline uint32_t svga2d_fifo_next(uint32_t pos,uint32_t min,uint32_t max){return pos+4==max?min:pos+4;}
static inline bool svga2d_fifo_empty_space(uint32_t min,uint32_t max,uint32_t next,uint32_t stop,size_t words){
    return svga2d_fifo_range(min,max,next,stop)&&next==stop&&words&&words<=(max-min-4)/4;
}
#endif
