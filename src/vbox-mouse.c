/* SPDX-License-Identifier: GPL-2.0-only */
/* Independent, mouse-only driver for the documented VirtualBox VMMDev PIO
   interface. No shared folders, clipboard, credentials or other host
   services are requested. Protocol reference: Oracle VMMDev.h and the
   VirtualBox MouseInput developer documentation. */
#include "os.h"

enum { VBOX_GET_MOUSE=1, VBOX_SET_MOUSE=2, VBOX_GUEST_INFO=50,
       VBOX_HEADER_VERSION=0x10001, VBOX_INTERFACE_VERSION=0x10004,
       VBOX_GUEST_ABSOLUTE=1, VBOX_HOST_ABSOLUTE=2 };
struct vbox_pointer_request {
    uint32_t bytes,version,type;
    int32_t result;
    uint32_t reserved,requestor;
    uint32_t features;
    int32_t x,y;
};
_Static_assert(sizeof(struct vbox_pointer_request)==36,"VMMDev mouse request layout");
static volatile struct vbox_pointer_request req __attribute__((aligned(16)));
static uint16_t request_port;
static bool enabled,valid;
static uint16_t previous_x,previous_y;
static unsigned last_buttons;
#ifdef __x86_64__
static uint64_t next_poll;
#endif

static bool perform(uint32_t type,uint32_t size,uint32_t features,int32_t x,int32_t y){
    if(!request_port)return false;
    req=(struct vbox_pointer_request){size,VBOX_HEADER_VERSION,type,-1,0,0,features,x,y};
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outl(request_port,(uint32_t)(uintptr_t)&req);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return req.result>=0;
}
static bool query(unsigned *x,unsigned *y){
    if(!enabled||!perform(VBOX_GET_MOUSE,36,0,0,0)||
       !(req.features&VBOX_HOST_ABSOLUTE)||req.x<0||req.x>65535||req.y<0||req.y>65535){
        valid=false;return false;
    }
    *x=(unsigned)req.x;*y=(unsigned)req.y;return true;
}
static unsigned normalize(unsigned axis){return (axis*32767u+32767u)/65535u;}
void vbox_mouse_init(void){
    uint32_t dev=pci_find(0x80ee,0xcafe);
    if(dev==UINT32_MAX)return;
    uint32_t bar=pci_read(dev,0x10);
    if(!(bar&1)||!(bar&~3u)||(bar&~3u)>0xfffcu||
       (uintptr_t)&req>UINT32_MAX-sizeof(req))return;
    request_port=(uint16_t)(bar&~3u);
    pci_write(dev,4,(pci_read(dev,4)&0xffffu)|1u);
    /* Report the actual supported interface and Unknown guest OS type;
       do not identify this independent kernel as Windows or Linux. */
    if(!perform(VBOX_GUEST_INFO,32,VBOX_INTERFACE_VERSION,0,0)||
       !perform(VBOX_SET_MOUSE,36,VBOX_GUEST_ABSOLUTE,0,0)){
        request_port=0;return;
    }
    enabled=true;
    print("VirtualBox absolute mouse ready\n");
}
/* The legacy VMMDev coordinate request has no button state. The PS/2
   packet remains authoritative for buttons, including its release. */
bool vbox_mouse_packet(unsigned buttons){
    last_buttons=buttons&3u;
    unsigned x,y;
    if(!query(&x,&y))return false;
    previous_x=(uint16_t)x;previous_y=(uint16_t)y;valid=true;
    ui_mouse_absolute(normalize(x),normalize(y),last_buttons);
    return true;
}
void vbox_mouse_poll(void){
#ifdef __x86_64__
    if(!enabled)return;
    uint64_t now;
    if(!guest_monotonic_ms(&now)||now<next_poll)return;
    next_poll=now+16;
    unsigned x,y;
    if(!query(&x,&y))return;
    if(valid&&x==previous_x&&y==previous_y)return;
    previous_x=(uint16_t)x;previous_y=(uint16_t)y;valid=true;
    ui_mouse_absolute(normalize(x),normalize(y),last_buttons);
#endif
}
