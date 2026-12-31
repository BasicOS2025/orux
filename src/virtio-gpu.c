/* SPDX-License-Identifier: GPL-2.0-only */
/* QEMU modern PCI VirtIO GPU control queue, explicit 2D mirror only.
 * Independently implemented from OASIS VIRTIO 1.3 sections 2.7, 3.1, 4.1, 5.7:
 * https://docs.oasis-open.org/virtio/virtio/v1.3/virtio-v1.3.html
 * No 3D features, DMA to clients, GPU compute, firmware or passthrough. */
#include "storage.h"
#include "gpu-pci.h"
#include "virtio-gpu-policy.h"
#ifdef __x86_64__
#include <cpuid.h>
enum { QUEUE_SIZE=8, CAP_COMMON=1, CAP_NOTIFY=2, PCI_CAP_VENDOR=9,
       ACK=1, DRIVER=2, DRIVER_OK=4, FEATURES_OK=8, FAILED=128,
       DESC_NEXT=1, DESC_WRITE=2, NO_INTERRUPT=1, FENCE=1, RESOURCE=1,
       GET_DISPLAY_INFO=0x100, RESOURCE_CREATE_2D=0x101, SET_SCANOUT=0x103,
       RESOURCE_FLUSH=0x104, TRANSFER_2D=0x105, ATTACH_BACKING=0x106,
       OK_NODATA=0x1100, OK_DISPLAY_INFO=0x1101, B8G8R8X8=2 };
struct ctrl_hdr { uint32_t type,flags; uint64_t fence_id; uint32_t ctx_id,pad; };
struct gpu_rect { uint32_t x,y,w,h; };
struct display_one { struct gpu_rect r; uint32_t enabled,flags; };
struct display_info { struct ctrl_hdr hdr; struct display_one modes[16]; };
struct create_2d { struct ctrl_hdr hdr; uint32_t id,format,width,height; };
struct attach_2d { struct ctrl_hdr hdr; uint32_t id,count; uint64_t address; uint32_t length,pad; };
struct scanout_2d { struct ctrl_hdr hdr; struct gpu_rect r; uint32_t scanout,id; };
struct transfer_2d { struct ctrl_hdr hdr; struct gpu_rect r; uint64_t offset; uint32_t id,pad; };
struct flush_2d { struct ctrl_hdr hdr; struct gpu_rect r; uint32_t id,pad; };
struct vdesc { uint64_t address; uint32_t length; uint16_t flags,next; };
struct vavail { uint16_t flags,idx,ring[QUEUE_SIZE],used_event; };
struct vused_one { uint32_t id,length; };
struct vused { uint16_t flags,idx; struct vused_one ring[QUEUE_SIZE]; uint16_t avail_event; };
_Static_assert(sizeof(struct ctrl_hdr)==24&&sizeof(struct display_info)==408&&sizeof(struct create_2d)==40&&
    sizeof(struct attach_2d)==48&&sizeof(struct scanout_2d)==48&&sizeof(struct transfer_2d)==56&&sizeof(struct flush_2d)==48,
    "VirtIO GPU protocol layout");
_Static_assert(sizeof(struct vdesc)==16&&offsetof(struct vavail,ring)==4&&offsetof(struct vused,ring)==4,"split ring layout");
static struct vdesc desc[QUEUE_SIZE] __attribute__((aligned(16)));
static volatile struct vavail avail __attribute__((aligned(2)));
static volatile struct vused used __attribute__((aligned(4)));
static uint8_t request[64] __attribute__((aligned(8)));
static union { struct ctrl_hdr hdr; struct display_info info; } response __attribute__((aligned(8)));
static volatile uint8_t *common;
static volatile uint16_t *notify_port;
static uint32_t pci=UINT32_MAX;
static uint16_t original_cmd;
static unsigned width,height,scanout;
static uint64_t fence;
static bool active,owned,poisoned;
struct cap { uint8_t bar; uint32_t offset,length,multiplier; };
struct bar { uint64_t base,size; };
static inline void barrier(void){__asm__ volatile("mfence":::"memory");}
static inline uint8_t c8(unsigned offset){return common[offset];}
static inline uint16_t c16(unsigned offset){return *(volatile uint16_t *)(common+offset);}
static inline uint32_t c32(unsigned offset){return *(volatile uint32_t *)(common+offset);}
static inline void w8(unsigned offset,uint8_t v){common[offset]=v;}
static inline void w16(unsigned offset,uint16_t v){*(volatile uint16_t *)(common+offset)=v;}
static inline void w32(unsigned offset,uint32_t v){*(volatile uint32_t *)(common+offset)=v;}
static inline void w64(unsigned offset,uint64_t v){w32(offset,(uint32_t)v);w32(offset+4,(uint32_t)(v>>32));}
static uint8_t cfg8(uint32_t dev,unsigned o){return (uint8_t)(pci_read(dev,o)>>(8*(o&3)));}
static bool supported_vm(void){
    unsigned a,b,c,d;
    if(!__get_cpuid(1,&a,&b,&c,&d)||!(c&(1u<<31)))return false;
    __cpuid(0x40000000,a,b,c,d);
    /* QEMU TCG and KVM only; don't probe physical hardware or other VMMs. */
    return (b==0x54474354u&&c==0x43544743u&&d==0x47435447u)||
           (b==0x4b4d564bu&&c==0x564b4d56u&&d==0x0000004du);
}
static uint32_t find_device(void){
    uint32_t match=UINT32_MAX;
    for(uint32_t slot=0;slot<65536;++slot){
        uint32_t dev=slot<<8;
        if(pci_read(dev,0)!=UINT32_C(0x10501af4))continue;
        if((pci_read(dev,8)>>16)!=0x0380u)continue; /* non-VGA secondary only */
        if(match!=UINT32_MAX)return UINT32_MAX; /* ambiguous ownership */
        match=dev;
    }
    return match;
}
static bool capabilities(uint32_t dev,struct cap *cfg,struct cap *notify){
    if(!((pci_read(dev,4)>>16)&0x10u)||((pci_read(dev,0xc)>>16)&0x7f))return false;
    unsigned p=cfg8(dev,0x34);uint64_t visited=0;
    while(p){
        if(p<0x40||p>0xfcu||(p&3)||visited&(UINT64_C(1)<<(p/4)))return false;
        visited|=UINT64_C(1)<<(p/4);
        unsigned next=cfg8(dev,p+1);
        if(cfg8(dev,p)==PCI_CAP_VENDOR){
            unsigned len=cfg8(dev,p+2),kind=cfg8(dev,p+3);
            if(len<4||len>256-p)return false;
            if(kind==CAP_COMMON||kind==CAP_NOTIFY){
                if(len<(kind==CAP_NOTIFY?20u:16u))return false;
                struct cap *c=kind==CAP_COMMON?cfg:notify;
                if(c->length)return false;
                c->bar=cfg8(dev,p+4);c->offset=pci_read(dev,p+8);c->length=pci_read(dev,p+12);
                if(c->bar>=6||!c->length)return false;
                if(kind==CAP_NOTIFY)c->multiplier=pci_read(dev,p+16);
            }
        }
        p=next;
    }
    return cfg->length>=56&&notify->length>=2&&!(cfg->offset&7)&&!(notify->offset&1);
}
/* BAR sizing writes are strictly limited to the one explicitly selected
 * emulated GPU; PCI decoding and bus mastering are disabled by caller. */
static bool probe_bar(unsigned index,struct bar *out){
    struct gpu_pci_bar b={0};uint32_t low=0,high=0;
    for(unsigned i=0;i<=index;){
        low=pci_read(pci,0x10+i*4);high=i+1<6?pci_read(pci,0x14+i*4):0;
        b=gpu_pci_decode_bar(low,high,6-i);
        if(i==index)break;
        if(i+b.slots>index)return false; /* 64-bit high half is not a BAR */
        i+=b.slots;
    }
    if(b.kind!=GPU_BAR_MEMORY32&&b.kind!=GPU_BAR_MEMORY64)return false;
    unsigned reg=0x10+index*4;
    pci_write(pci,reg,UINT32_MAX);
    if(b.slots==2)pci_write(pci,reg+4,UINT32_MAX);
    uint32_t ml=pci_read(pci,reg)&~15u,mh=b.slots==2?pci_read(pci,reg+4):UINT32_MAX;
    if(b.slots==2)pci_write(pci,reg+4,high);
    pci_write(pci,reg,low);
    if(pci_read(pci,reg)!=low||(b.slots==2&&pci_read(pci,reg+4)!=high))return false;
    uint64_t mask=((uint64_t)mh<<32)|ml, size=~mask+1;
    if(!vgpu_bar_range(b.base,size))return false;
    *out=(struct bar){b.base,size};return true;
}
static void *map_cap(struct cap c,struct bar b,unsigned within,unsigned span){
    if(!vgpu_range(b.size,c.offset,c.length)||!vgpu_range(c.length,within,span))return NULL;
    return hardware_mmio(b.base+c.offset+within,span);
}
static bool wait_reset(void){
    w8(20,0);barrier();
    for(unsigned spin=0;spin<1000000;spin++){
        if(!c8(20))return true;
        relax();
    }
    return false;
}
static bool stop_device(void){
    active=false;
    if(owned){
        if(!wait_reset()){
            /* A stuck device may still own the ring and buffers. Never
             * resubmit them; remove bus mastering and leave interrupts off. */
            poisoned=true;pci_write(pci,4,(original_cmd&~7u)|0x400u);
        }else pci_write(pci,4,original_cmd);
    }else if(pci!=UINT32_MAX)pci_write(pci,4,original_cmd);
    owned=false;common=NULL;notify_port=NULL;pci=UINT32_MAX;return !poisoned;
}
static bool fail(const char *stage){
    if(owned)w8(20,c8(20)|FAILED);
    stop_device();print("VIRTIO_GPU_2D_FAIL stage=");print(stage);print("\n");return false;
}
static bool command(void *data,unsigned len,uint32_t expected,unsigned expected_len){
    if(!owned||!notify_port||len<sizeof(struct ctrl_hdr)||len>sizeof(request)||expected_len<sizeof(struct ctrl_hdr)||expected_len>sizeof(response)||
       (c8(20)&(DRIVER_OK|FAILED|64u))!=DRIVER_OK)return false;
    struct ctrl_hdr *hdr=data;
    if(fence==UINT64_MAX)return false;
    hdr->flags=FENCE;hdr->fence_id=++fence;
    memset(request,0,sizeof(request));memcpy(request,data,len);memset(&response,0,sizeof(response));
    desc[0]=(struct vdesc){(uintptr_t)request,len,DESC_NEXT,1};
    desc[1]=(struct vdesc){(uintptr_t)&response,expected_len,DESC_WRITE,0};
    uint16_t old=used.idx,idx=avail.idx;
    if(old!=idx)return false;
    avail.ring[idx%QUEUE_SIZE]=0;barrier();avail.idx=(uint16_t)(idx+1);barrier();
    *notify_port=0;barrier();
    uint64_t start=0,now;bool time=guest_monotonic_ms(&start);
    for(unsigned spin=0;spin<2000000;spin++){
        if(used.idx!=(uint16_t)old){
            barrier();
            if(used.idx!=(uint16_t)(old+1)||used.ring[old%QUEUE_SIZE].id!=0||used.ring[old%QUEUE_SIZE].length!=expected_len)return false;
            return response.hdr.type==expected&&response.hdr.flags==FENCE&&response.hdr.fence_id==fence;
        }
        if((spin&1023u)==0&&time&&guest_monotonic_ms(&now)&&now>=start&&now-start>=500)return false;
        relax();
    }
    return false;
}
static bool present(unsigned x,unsigned y,unsigned w,unsigned h){
    if(!vgpu_rect(width,height,x,y,w,h))return false;
    struct gpu_rect rect={x,y,w,h};
    struct transfer_2d t={.hdr.type=TRANSFER_2D,.r=rect,.offset=((uint64_t)y*width+x)*4,.id=RESOURCE};
    struct flush_2d f={.hdr.type=RESOURCE_FLUSH,.r=rect,.id=RESOURCE};
    return command(&t,sizeof(t),OK_NODATA,sizeof(struct ctrl_hdr))&&command(&f,sizeof(f),OK_NODATA,sizeof(struct ctrl_hdr));
}
bool virtio_gpu_start(struct framebuffer fb){
    if(active)return true;
    if(poisoned||!supported_vm()||!fb.base||fb.width!=1024||fb.height!=768||fb.pitch!=fb.width)return false;
    size_t bytes=(size_t)fb.pitch*fb.height*4;
    if(!vgpu_dma32((uintptr_t)fb.base,bytes,4)||!vgpu_dma32((uintptr_t)desc,sizeof(desc),16)||
       !vgpu_dma32((uintptr_t)&avail,sizeof(avail),2)||!vgpu_dma32((uintptr_t)&used,sizeof(used),4)||
       !vgpu_dma32((uintptr_t)request,sizeof(request),8)||!vgpu_dma32((uintptr_t)&response,sizeof(response),8))return false;
    uint32_t dev=find_device();struct cap cfg={0},notification={0};
    if(dev==UINT32_MAX||!capabilities(dev,&cfg,&notification))return false;
    pci=dev;original_cmd=(uint16_t)pci_read(pci,4);
    pci_write(pci,4,(original_cmd&~7u)|0x400u);
    if(pci_read(pci,4)&7u)return fail("disable-decode");
    struct bar cfg_bar={0},notify_bar={0};
    if(!probe_bar(cfg.bar,&cfg_bar))return fail("common-bar");
    if(notification.bar==cfg.bar)notify_bar=cfg_bar;
    else if(!probe_bar(notification.bar,&notify_bar))return fail("notify-bar");
    common=map_cap(cfg,cfg_bar,0,56);
    if(!common||!vgpu_range(notify_bar.size,notification.offset,notification.length))return fail("cap-range");
    pci_write(pci,4,(original_cmd&~7u)|2u|0x400u);
    if((pci_read(pci,4)&7u)!=2u)return fail("enable-memory");
    if(c8(20)!=0)return fail("already-owned");
    owned=true;
    if(!wait_reset())return fail("reset");
    w8(20,ACK);w8(20,ACK|DRIVER);
    w32(0,1);uint32_t features=c32(4);
    if(!(features&1u))return fail("modern-feature");
    w32(8,0);w32(12,0);w32(8,1);w32(12,1); /* only VERSION_1 */
    w8(20,ACK|DRIVER|FEATURES_OK);
    if(!(c8(20)&FEATURES_OK)||!c16(18))return fail("features");
    w16(22,0);
    if(c16(24)<QUEUE_SIZE||c16(28))return fail("queue-size");
    uint64_t notify_off=(uint64_t)c16(30)*notification.multiplier;
    if(notify_off>UINT32_MAX||(notify_off&1))return fail("notify-offset");
    notify_port=map_cap(notification,notify_bar,(unsigned)notify_off,2);
    if(!notify_port)return fail("notify-range");
    memset(desc,0,sizeof(desc));memset((void *)&avail,0,sizeof(avail));memset((void *)&used,0,sizeof(used));
    avail.flags=NO_INTERRUPT;fence=0;
    w16(24,QUEUE_SIZE);if(c16(24)!=QUEUE_SIZE)return fail("queue-negotiate");
    w16(26,0xffff);w64(32,(uintptr_t)desc);w64(40,(uintptr_t)&avail);w64(48,(uintptr_t)&used);
    barrier();w16(28,1);if(c16(28)!=1)return fail("queue-enable");
    pci_write(pci,4,(original_cmd&~7u)|6u|0x400u);
    if((pci_read(pci,4)&7u)!=6u)return fail("busmaster");
    w8(20,ACK|DRIVER|FEATURES_OK|DRIVER_OK);
    if((c8(20)&(DRIVER_OK|FAILED|64u))!=DRIVER_OK)return fail("driver-ok");
    struct ctrl_hdr info={.type=GET_DISPLAY_INFO};
    if(!command(&info,sizeof(info),OK_DISPLAY_INFO,sizeof(struct display_info)))return fail("display-info");
    scanout=16;
    for(unsigned i=0;i<16;i++)if(response.info.modes[i].enabled&&response.info.modes[i].r.w>=fb.width&&response.info.modes[i].r.h>=fb.height){scanout=i;break;}
    if(scanout==16)return fail("display-mode");
    print("VIRTIO_GPU_DISPLAY_INFO scanout=");number(scanout);print(" width=");number(response.info.modes[scanout].r.w);
    print(" height=");number(response.info.modes[scanout].r.h);print("\n");
    width=fb.width;height=fb.height;
    struct create_2d create={.hdr.type=RESOURCE_CREATE_2D,.id=RESOURCE,.format=B8G8R8X8,.width=width,.height=height};
    if(!command(&create,sizeof(create),OK_NODATA,sizeof(struct ctrl_hdr)))return fail("create");
    struct attach_2d attach={.hdr.type=ATTACH_BACKING,.id=RESOURCE,.count=1,.address=(uintptr_t)fb.base,.length=(uint32_t)bytes};
    if(!command(&attach,sizeof(attach),OK_NODATA,sizeof(struct ctrl_hdr)))return fail("attach");
    struct scanout_2d set={.hdr.type=SET_SCANOUT,.r={0,0,width,height},.scanout=scanout,.id=RESOURCE};
    if(!command(&set,sizeof(set),OK_NODATA,sizeof(struct ctrl_hdr)))return fail("set-scanout");
    if(!present(0,0,width,height))return fail("first-present");
    active=true;print("VIRTIO_GPU_2D_PRESENT_OK 1024x768 CPU canvas mirror\n");return true;
}
bool virtio_gpu_active(void){return active;}
bool virtio_gpu_stop(void){return active?stop_device():!poisoned;}
void virtio_gpu_present(unsigned x,unsigned y,unsigned w,unsigned h){
    if(active&&!present(x,y,w,h))(void)fail("present");
}
#else
bool virtio_gpu_start(struct framebuffer fb){(void)fb;return false;}
bool virtio_gpu_active(void){return false;}
bool virtio_gpu_stop(void){return true;}
void virtio_gpu_present(unsigned x,unsigned y,unsigned w,unsigned h){(void)x;(void)y;(void)w;(void)h;}
#endif
