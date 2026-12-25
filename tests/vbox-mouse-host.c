/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/os.h"
static void mock_outl(uint16_t port,uint32_t ptr);
#define outl mock_outl
#include "../src/vbox-mouse.c"
#undef outl
static uint32_t bar=0x1001;
static bool present=true,fail_set,host_abs=true,fail_get;
static int32_t host_x=12345,host_y=54321;
static unsigned queries,clicks,actual_x,actual_y,actual_buttons;
static uint64_t clock_ms;
uint32_t pci_find(uint16_t vendor,uint16_t dev){assert(vendor==0x80ee&&dev==0xcafe);return present?1:UINT32_MAX;}
uint32_t pci_read(uint32_t d,unsigned r){assert(d==1);return r==0x10?bar:0;}
void pci_write(uint32_t d,unsigned r,uint32_t v){assert(d==1&&r==4&&v==1);}
void print(const char *s){(void)s;}
bool guest_monotonic_ms(uint64_t *v){*v=clock_ms;return true;}
void ui_mouse_absolute(unsigned x,unsigned y,unsigned b){actual_x=x;actual_y=y;actual_buttons=b;++clicks;}
static void mock_outl(uint16_t p,uint32_t ptr){
 assert(p==0x1000&&ptr==(uint32_t)(uintptr_t)&req);
 volatile struct vbox_pointer_request *r=(void *)(uintptr_t)ptr;
 assert(r->version==0x10001&&r->result==-1&&!r->reserved&&!r->requestor);
 if(r->type==VBOX_GUEST_INFO){assert(r->bytes==32&&r->features==0x10004&&r->x==0);}
 else if(r->type==VBOX_SET_MOUSE){assert(r->bytes==36&&r->features==1);if(fail_set)return;}
 else{assert(r->type==VBOX_GET_MOUSE&&r->bytes==36);++queries;if(fail_get)return;r->features=host_abs?2:0;r->x=host_x;r->y=host_y;}
 r->result=0;
}
int main(void){
 present=false;vbox_mouse_init();assert(!enabled&&!vbox_mouse_packet(1)&&!queries);
 present=true;bar=0x1000;vbox_mouse_init();assert(!enabled);
 bar=0x1001;fail_set=true;vbox_mouse_init();assert(!enabled&&!request_port);
 fail_set=false;vbox_mouse_init();assert(enabled&&request_port==0x1000);
 assert(vbox_mouse_packet(1)&&actual_buttons==1&&actual_x==normalize(12345)&&actual_y==normalize(54321));
 assert(vbox_mouse_packet(0)&&actual_buttons==0);
 host_abs=false;assert(!vbox_mouse_packet(1)&&!valid);
 host_abs=true;host_x=-1;assert(!vbox_mouse_packet(0));
 host_x=65535;host_y=0;assert(vbox_mouse_packet(2)&&actual_x==32767&&actual_y==0&&actual_buttons==2);
 unsigned sent=clicks;vbox_mouse_poll();assert(clicks==sent);
 host_x=0;host_y=65535;clock_ms=15;vbox_mouse_poll();assert(clicks==sent);
 clock_ms=16;vbox_mouse_poll();assert(clicks==sent+1&&actual_x==0&&actual_y==32767&&actual_buttons==2);
 fail_get=true;assert(!vbox_mouse_packet(0));assert(!valid);
 puts("VBOX_MOUSE_PROTOCOL_OK");
}
