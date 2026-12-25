/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/hid-absolute.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Independently assembled report-mode mouse fixture: buttons, padding,
   unsigned 15-bit logical axes packed in 16-bit fields, relative wheel. */
static const uint8_t descriptor[]={
  0x05,1,0x09,2,0xa1,1,0x09,1,0xa1,0,
  0x05,9,0x19,1,0x29,3,0x15,0,0x25,1,0x75,1,0x95,3,0x81,2,
  0x75,5,0x95,1,0x81,1,
  0x05,1,0x09,0x30,0x09,0x31,0x15,0,0x26,0xff,0x7f,0x75,16,0x95,2,0x81,2,
  0x09,0x38,0x15,0x81,0x25,0x7f,0x75,8,0x95,1,0x81,6,0xc0,0xc0
};
int main(void){
 struct hid_absolute_layout l;
 assert(hid_absolute_parse(descriptor,sizeof(descriptor),&l));
 assert(l.x.bit==8&&l.y.bit==24&&l.bits==48);
 unsigned x,y,b;
 uint8_t packet[]={3,0xff,0x7f,0,0,0xff};
 assert(hid_absolute_decode(&l,packet,sizeof(packet),&x,&y,&b)&&x==32767&&y==0&&b==3);
 packet[0]=0;packet[1]=0;packet[2]=0;packet[3]=0xff;packet[4]=0x7f;
 assert(hid_absolute_decode(&l,packet,sizeof(packet),&x,&y,&b)&&x==0&&y==32767&&b==0);
 assert(!hid_absolute_decode(&l,packet,4,&x,&y,&b));
 packet[4]=0x80;assert(!hid_absolute_decode(&l,packet,sizeof(packet),&x,&y,&b));
 uint8_t bad[sizeof(descriptor)];
 for(size_t i=0;i<sizeof(descriptor);i++)assert(!hid_absolute_parse(descriptor,i,&l));
 memcpy(bad,descriptor,sizeof(bad));bad[3]=4;assert(!hid_absolute_parse(bad,sizeof(bad),&l)); /* joystick */
 memcpy(bad,descriptor,sizeof(bad));bad[48]=6;assert(!hid_absolute_parse(bad,sizeof(bad),&l)); /* relative axes */
 uint8_t numbered[sizeof(descriptor)+2];memcpy(numbered,descriptor,6);numbered[6]=0x85;numbered[7]=7;memcpy(numbered+8,descriptor+6,sizeof(descriptor)-6);
 assert(hid_absolute_parse(numbered,sizeof(numbered),&l)&&l.report_id==7&&l.x.bit==16&&l.y.bit==32);
 uint8_t idpacket[]={7,1,0x00,0x40,0x00,0x20,0};
 assert(hid_absolute_decode(&l,idpacket,sizeof(idpacket),&x,&y,&b)&&x==16384&&y==8192&&b==1);
 idpacket[0]=8;assert(!hid_absolute_decode(&l,idpacket,sizeof(idpacket),&x,&y,&b));
 puts("HID_ABSOLUTE_LAYOUT_OK");
}
