/* SPDX-License-Identifier: GPL-2.0-only */
/* Independent implementation of legacy SVGA II indexed registers and
 * FIFO UPDATE/RECT_FILL/RECT_COPY protocol. References: official QEMU
 * hw/display/vmware_vga.c (v10.0.13), VMware SVGA interface, Linux vmwgfx
 * device headers and VirtualBox DevVGA-SVGA.cpp. No 3D commands or GMR DMA. */
#include "storage.h"
#include "svga2d-policy.h"
#include "native_bytes.h"
#ifdef __x86_64__
#include <cpuid.h>
enum { REG_ID=0, REG_ENABLE=1, REG_WIDTH=2, REG_HEIGHT=3, REG_MAX_WIDTH=4, REG_MAX_HEIGHT=5,
       REG_BPP=7, REG_RED=9, REG_GREEN=10, REG_BLUE=11, REG_PITCH=12, REG_FB_START=13, REG_FB_OFFSET=14,
       REG_VRAM=15, REG_FB_SIZE=16, REG_CAPS=17, REG_MEM_START=18, REG_MEM_SIZE=19,
       REG_CONFIG_DONE=20, REG_SYNC=21, REG_BUSY=22,
       FIFO_MIN=0, FIFO_MAX=1, FIFO_NEXT=2, FIFO_STOP=3,
       CMD_UPDATE=1, CMD_FILL=2, CMD_COPY=3, WIDTH=1024, HEIGHT=768, TILE=64,
       TILE_COUNT=WIDTH/TILE*(HEIGHT/TILE), COMMAND_WORDS=TILE_COUNT*7+5 };
static volatile uint32_t *fifo;
static uint32_t *video;
static uint32_t fifo_max,caps;
static uint16_t port;
static uint32_t original_id,original_width,original_height,original_bpp,original_fifo[4];
static bool active,owned,poisoned,verify_next,verify_until_offload,first_update,warmup_clock;
static uint64_t warmup_until;
_Static_assert(WIDTH%TILE==0&&HEIGHT%TILE==0,"whole tiles");
static inline void barrier(void){__asm__ volatile("mfence":::"memory");}
static uint32_t reg_read(unsigned reg){outl(port,reg);return inl((uint16_t)(port+1));}
static void reg_write(unsigned reg,uint32_t value){outl(port,reg);outl((uint16_t)(port+1),value);}
static bool supported_vm(void){
    unsigned a,b,c,d;
    if(!__get_cpuid(1,&a,&b,&c,&d)||!(c&(1u<<31)))return false;
    __cpuid(0x40000000,a,b,c,d);
    return (b==0x54474354u&&c==0x43544743u&&d==0x47435447u)|| /* QEMU TCG */
           (b==0x4b4d564bu&&c==0x564b4d56u&&d==0x0000004du)|| /* KVM */
           (b==0x786f4256u&&c==b&&d==b); /* VBoxVBoxVBox */
}
static uint32_t find_device(void){
    uint32_t match=UINT32_MAX;
    for(uint32_t slot=0;slot<65536;++slot){
        uint32_t dev=slot<<8;
        if(pci_read(dev,0)!=UINT32_C(0x040515ad)||(pci_read(dev,8)>>16)!=0x0300u)continue;
        if(match!=UINT32_MAX)return UINT32_MAX;
        match=dev;
    }
    return match;
}
struct bar { uint32_t base,size; };
/* Probe only the three standard SVGA II BARs on the one selected virtual
 * adapter, with PCI decode disabled. Restore each immediately. */
static bool probe_bar(uint32_t dev,unsigned index,bool io,struct bar *out){
    unsigned r=0x10+index*4;uint32_t original=pci_read(dev,r);
    if(original==UINT32_MAX||((original&1u)!=io)||(!io&&(original&6u)))return false;
    uint32_t mask=io?~3u:~15u,base=original&mask;
    pci_write(dev,r,UINT32_MAX);uint32_t encoded=pci_read(dev,r)&mask;
    pci_write(dev,r,original);
    if(pci_read(dev,r)!=original)return false;
    uint32_t size=~encoded+1;
    if(io?!svga2d_io_bar(base,size):!svga2d_bar(base,size,index==1?256u*1024*1024:16u*1024*1024))return false;
    *out=(struct bar){base,size};return true;
}
static bool wait_idle(uint32_t stop){
    uint64_t start=0,now;bool timed=guest_monotonic_ms(&start);
    for(unsigned spin=0;spin<3000000;spin++){
        if(fifo[FIFO_STOP]==stop&&reg_read(REG_BUSY)==0){barrier();return true;}
        if(!(spin&1023u)&&timed&&guest_monotonic_ms(&now)&&now>=start&&now-start>=1000)return false;
        relax();
    }
    return false;
}
/* No partial command is ever published. Only fixed-length, validated 2D
 * words built by kernel code reach this FIFO. Prior work must be drained. */
static bool submit(const uint32_t *words,size_t count){
    if(!owned||!fifo||!words||count>COMMAND_WORDS||reg_read(REG_CONFIG_DONE)!=1||reg_read(REG_ENABLE)!=1)return false;
    uint32_t n=fifo[FIFO_NEXT],s=fifo[FIFO_STOP];
    if(fifo[FIFO_MIN]!=SVGA2D_FIFO_MIN||fifo[FIFO_MAX]!=fifo_max||
       !svga2d_fifo_empty_space(SVGA2D_FIFO_MIN,fifo_max,n,s,count)||reg_read(REG_BUSY))return false;
    for(size_t i=0;i<count;i++){fifo[n/4]=words[i];n=svga2d_fifo_next(n,SVGA2D_FIFO_MIN,fifo_max);}
    barrier();fifo[FIFO_NEXT]=n;barrier();reg_write(REG_SYNC,1);
    return wait_idle(n)&&fifo[FIFO_NEXT]==n;
}
/* Zero is a reset sentinel observed on VBox, not a protocol ID accepted
 * by REG_ID. Leave a negotiated ID2 in a stopped, unconfigured adapter;
 * never write the unsupported zero value or claim the ID was restored. */
static void restore_protocol_id(void){
    if(svga2d_known_id(original_id)){
        if(reg_read(REG_ID)!=original_id)reg_write(REG_ID,original_id);
    }else if(original_id==0&&reg_read(REG_ID)==UINT32_C(0x90000002)){
        print("SVGA2D_RESET_ID2_RETAINED_NO_OWNER\n");
    }
}
static bool stop_device(void){
    active=false;verify_next=false;verify_until_offload=false;first_update=false;warmup_clock=false;
    if(owned){
        bool drain=reg_read(REG_BUSY)==0&&fifo[FIFO_NEXT]==fifo[FIFO_STOP];
        reg_write(REG_CONFIG_DONE,0);reg_write(REG_ENABLE,0);barrier();
        bool stopped=reg_read(REG_CONFIG_DONE)==0&&reg_read(REG_ENABLE)==0;
        if(drain&&stopped){
            for(unsigned i=0;i<4;i++)fifo[i]=original_fifo[i];
            barrier();reg_write(REG_WIDTH,original_width);reg_write(REG_HEIGHT,original_height);
            if(original_bpp==32)reg_write(REG_BPP,original_bpp);
            restore_protocol_id();
        }else poisoned=true;
    }
    owned=false;fifo=NULL;video=NULL;port=0;caps=0;ui_request_redraw();return !poisoned;
}
static bool fail(const char *stage){
    (void)stop_device();print("SVGA2D_FAIL stage=");print(stage);print("\n");return false;
}
bool svga2d_start(struct framebuffer fb,bool copy_only){
    if(active)return !copy_only||!(caps&SVGA2D_FILL_CAP);
    if(poisoned||!supported_vm())return false;
    if(!fb.base||fb.width!=WIDTH||fb.height!=HEIGHT||fb.pitch!=WIDTH){print("SVGA2D_ADMISSION framebuffer width=");number(fb.width);print(" height=");number(fb.height);print(" pitch=");number(fb.pitch);print("\n");return false;}
    uint32_t dev=find_device();if(dev==UINT32_MAX)return false;
    if((pci_read(dev,0xc)>>16)&0x7f)return false;
    uint16_t cmd=(uint16_t)pci_read(dev,4);
    if((cmd&3u)!=3u)return false; /* firmware owns a usable VGA mode */
    struct bar io={0},vr={0},fm={0};
    pci_write(dev,4,cmd&~7u);
    bool bars=(pci_read(dev,4)&7u)==0&&probe_bar(dev,0,true,&io)&&probe_bar(dev,1,false,&vr)&&probe_bar(dev,2,false,&fm);
    pci_write(dev,4,cmd);
    if(!bars||((uint16_t)pci_read(dev,4))!=cmd){print("SVGA2D_ADMISSION BAR rejection\n");return false;}
    port=(uint16_t)io.base;
    original_id=reg_read(REG_ID);original_width=reg_read(REG_WIDTH);original_height=reg_read(REG_HEIGHT);original_bpp=reg_read(REG_BPP);
    /* Do not take over a FIFO or SVGA mode already configured by another
     * driver. Select only known legacy IDs and admit advertised operations. */
    uint32_t enable=reg_read(REG_ENABLE),configuration=reg_read(REG_CONFIG_DONE),busy=reg_read(REG_BUSY);
    if(enable||configuration||busy){port=0;return false;}
    bool reset_profile=svga2d_reset_id_profile(original_id,enable,configuration,busy,
        original_width,original_height,original_bpp,io.size,vr.base,vr.size,fm.size,
        (uint64_t)(uintptr_t)fb.base,fb.width,fb.height,fb.pitch)&&
        ((uint64_t)vr.base+vr.size<=fm.base||(uint64_t)fm.base+fm.size<=vr.base);
    if(!svga2d_known_id(original_id)&&!reset_profile){port=0;return false;}
    if(original_id!=UINT32_C(0x90000002)){
        reg_write(REG_ID,UINT32_C(0x90000002));
        if(reg_read(REG_ID)!=UINT32_C(0x90000002)){restore_protocol_id();port=0;return false;}
        if(reset_profile)print("SVGA2D_RESET_ID2_NEGOTIATED\n");
    }
    if(reg_read(REG_ENABLE)||reg_read(REG_CONFIG_DONE)||reg_read(REG_BUSY)){
        /* Unexpected ownership after negotiation: do not touch mode/FIFO. */
        port=0;return false;
    }
    caps=reg_read(REG_CAPS)&(copy_only?SVGA2D_COPY_CAP:(SVGA2D_FILL_CAP|SVGA2D_COPY_CAP));
    uint32_t vram=reg_read(REG_VRAM),mem=reg_read(REG_MEM_SIZE),offset=reg_read(REG_FB_OFFSET);
    uint32_t frame_bytes=WIDTH*HEIGHT*4;
    bool geometry=caps&&reg_read(REG_MAX_WIDTH)>=WIDTH&&reg_read(REG_MAX_HEIGHT)>=HEIGHT&&original_bpp==32&&
        reg_read(REG_FB_START)==vr.base&&reg_read(REG_MEM_START)==fm.base&&vram<=vr.size&&offset<=vram&&frame_bytes<=vram-offset&&
        mem<=fm.size&&mem>=SVGA2D_FIFO_MIN+10240&&(uintptr_t)fb.base==(uint64_t)vr.base+offset;
    fifo_max=mem<SVGA2D_FIFO_LIMIT?mem:SVGA2D_FIFO_LIMIT;fifo_max&=~3u;
    if(!geometry||!svga2d_fifo_range(SVGA2D_FIFO_MIN,fifo_max,SVGA2D_FIFO_MIN,SVGA2D_FIFO_MIN)){
        print("SVGA2D_ADMISSION caps=");number(caps);print(" vram=");number(vram);print(" fifo=");number(mem);print(" bpp=");number(original_bpp);print("\n");
        restore_protocol_id();port=0;return false;
    }
    fifo=hardware_mmio(fm.base,fifo_max);video=fb.base;
    if(!fifo){restore_protocol_id();port=0;return false;}
    for(unsigned i=0;i<4;i++)original_fifo[i]=fifo[i];
    owned=true;
    fifo[FIFO_MIN]=SVGA2D_FIFO_MIN;fifo[FIFO_MAX]=fifo_max;fifo[FIFO_NEXT]=SVGA2D_FIFO_MIN;fifo[FIFO_STOP]=SVGA2D_FIFO_MIN;barrier();
    reg_write(REG_WIDTH,WIDTH);reg_write(REG_HEIGHT,HEIGHT);reg_write(REG_BPP,32);reg_write(REG_ENABLE,1);reg_write(REG_CONFIG_DONE,1);
    if(reg_read(REG_ENABLE)!=1||reg_read(REG_CONFIG_DONE)!=1||reg_read(REG_WIDTH)!=WIDTH||reg_read(REG_HEIGHT)!=HEIGHT||
       reg_read(REG_BPP)!=32||reg_read(REG_PITCH)!=WIDTH*4||reg_read(REG_RED)!=0xff0000||reg_read(REG_GREEN)!=0xff00||reg_read(REG_BLUE)!=0xff||
       reg_read(REG_FB_START)!=vr.base||reg_read(REG_FB_OFFSET)!=offset||reg_read(REG_FB_SIZE)<frame_bytes)return fail("mode");
    /* Let the host commit the same-sized scanout before its first commands. */
    hardware_delay(30);
    first_update=true;warmup_clock=guest_monotonic_ms(&warmup_until)&&warmup_until<=UINT64_MAX-500;
    if(warmup_clock)warmup_until+=500;
    active=true;verify_next=verify_until_offload=true;ui_request_redraw();print("SVGA2D_ACTIVE cap_fill=");number((caps&SVGA2D_FILL_CAP)!=0);print(" cap_copy=");number((caps&SVGA2D_COPY_CAP)!=0);print(" fifo_bytes=");number(fifo_max);print("\n");
    return true;
}
bool svga2d_active(void){return active;}
bool svga2d_stop(void){return active?stop_device():!poisoned;}
bool svga2d_arm_test(void){if(!active)return false;verify_next=true;verify_until_offload=false;ui_request_redraw();return true;}
/* Compare tiles of the existing CPU canvas. The operation from an earlier
 * non-overlapping tile is always ordered before its dependent FIFO copy. */
static bool equal_tile(const uint32_t *source,unsigned x,unsigned y,unsigned sx,unsigned sy){
    for(unsigned j=0;j<TILE;j++)for(unsigned i=0;i<TILE;i++)
        if(source[(y+j)*WIDTH+x+i]!=source[(sy+j)*WIDTH+sx+i])return false;
    return true;
}
static bool solid_tile(const uint32_t *source,unsigned x,unsigned y){
    uint32_t color=source[y*WIDTH+x];
    for(unsigned j=0;j<TILE;j++)for(unsigned i=0;i<TILE;i++)if(source[(y+j)*WIDTH+x+i]!=color)return false;
    return true;
}
static void append(uint32_t *cmd,size_t *n,const uint32_t *op,unsigned words){
    for(unsigned i=0;i<words;i++)cmd[(*n)++]=op[i];
}
bool svga2d_present_frame(struct framebuffer fb,const uint32_t *source){
    if(!active)return false;
    if(!source||fb.base!=video||fb.width!=WIDTH||fb.height!=HEIGHT||fb.pitch!=WIDTH)return fail("frame-geometry");
    uint64_t now=0;
    bool clock_ok=!warmup_clock||guest_monotonic_ms(&now);
    if(first_update||(warmup_clock&&(!clock_ok||now<warmup_until))){
        /* Some VMMs commit a newly enabled scanout on their next display
         * refresh, not synchronously with REG_ENABLE. Present the first
         * full frame with CPU writes plus UPDATE only. No early blits. */
        for(unsigned y=0;y<HEIGHT;y++)native_copy_bytes(video+y*WIDTH,source+y*WIDTH,WIDTH*4);
        uint32_t update[]={CMD_UPDATE,0,0,WIDTH,HEIGHT};
        if(!submit(update,5))return fail("warmup-update");
        if(first_update)print("SVGA2D_WARMUP_UPDATE_OK\n");
        first_update=false;
        if(!clock_ok||!warmup_clock){hardware_delay(500);warmup_clock=false;}
        if(verify_next&&!verify_until_offload){
            if(warmup_clock&&now<warmup_until){uint64_t left=warmup_until-now;hardware_delay((unsigned)(left<500?left:500));}
            ui_request_redraw();
        }
        return true;
    }
    warmup_clock=false;
    uint32_t words[COMMAND_WORDS];size_t n=0;unsigned fills=0,copies=0,cpu=0;
    bool verify=verify_next,until=verify_until_offload;verify_next=verify_until_offload=false;
    for(unsigned y=0;y<HEIGHT;y+=TILE)for(unsigned x=0;x<WIDTH;x+=TILE){
        bool copied=false,filled=false;unsigned sx=x,sy=y;
        if(caps&SVGA2D_COPY_CAP){
            if(x>=TILE&&equal_tile(source,x,y,x-TILE,y)){sx=x-TILE;copied=true;}
            else if(y>=TILE&&equal_tile(source,x,y,x,y-TILE)){sy=y-TILE;copied=true;}
        }
        if(!copied&&(caps&SVGA2D_FILL_CAP)&&solid_tile(source,x,y))filled=true;
        if(copied){uint32_t op[]={CMD_COPY,sx,sy,x,y,TILE,TILE};append(words,&n,op,7);copies++;}
        else if(filled){uint32_t op[]={CMD_FILL,source[y*WIDTH+x],x,y,TILE,TILE};append(words,&n,op,6);fills++;}
        else{for(unsigned j=0;j<TILE;j++)native_copy_bytes(video+(y+j)*WIDTH+x,source+(y+j)*WIDTH+x,TILE*4);cpu++;}
        if(verify&&(copied||filled)){
            /* Prove the actual FIFO writes even if the old frame was the same. */
            volatile uint32_t *dst=video+(y*WIDTH+x);
            *dst=source[y*WIDTH+x]^UINT32_C(0x00ffffff);
        }
    }
    uint32_t update[]={CMD_UPDATE,0,0,WIDTH,HEIGHT};append(words,&n,update,5);
    if(!submit(words,n))return fail("frame-fifo");
    if(verify&&until&&!fills&&!copies){verify_next=verify_until_offload=true;return true;}
    if(verify){
        const volatile uint32_t *actual=video;
        for(unsigned i=0;i<WIDTH*HEIGHT;i++)if(actual[i]!=source[i]){
            print("SVGA2D_FRAME_VERIFY_MISMATCH index=");number(i);print("\n");return fail("frame-pixels");
        }
        print(fills||copies?"SVGA2D_FRAME_VERIFY_OK":"SVGA2D_FRAME_VERIFY_NO_OFFLOAD");print(" fill=");number(fills);print(" copy=");number(copies);print(" cpu=");number(cpu);print(" pixels=");number(WIDTH*HEIGHT);print("\n");
    }
    return true;
}
void svga2d_flush_rect(unsigned x,unsigned y,unsigned w,unsigned h){
    if(!active)return;
    uint32_t words[]={CMD_UPDATE,x,y,w,h};
    if(!svga2d_rect(WIDTH,HEIGHT,x,y,w,h)||!submit(words,5))(void)fail("update-fifo");
}
#else
bool svga2d_start(struct framebuffer fb,bool copy_only){(void)fb;(void)copy_only;return false;}
bool svga2d_active(void){return false;}
bool svga2d_stop(void){return true;}
bool svga2d_arm_test(void){return false;}
bool svga2d_present_frame(struct framebuffer fb,const uint32_t *source){(void)fb;(void)source;return false;}
void svga2d_flush_rect(unsigned x,unsigned y,unsigned w,unsigned h){(void)x;(void)y;(void)w;(void)h;}
#endif
