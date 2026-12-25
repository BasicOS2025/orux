/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_HID_ABSOLUTE_H
#define BASICOS_HID_ABSOLUTE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* Deliberately bounded HID report-mode mouse subset: one input report,
   an application Mouse/Pointer collection, absolute unsigned X/Y axes,
   and one-bit left/right buttons. Reject other layouts instead of
   interpreting arbitrary keyboard, joystick or digitizer input as clicks. */
struct hid_absolute_axis { uint16_t bit,minimum,maximum; uint8_t width; };
struct hid_absolute_layout {
    struct hid_absolute_axis x,y;
    uint16_t left,right,bits;
    uint8_t report_id;
    bool has_left,has_right;
};
static inline bool hid_absolute_parse(const uint8_t *d,size_t n,struct hid_absolute_layout *out){
    struct hid_absolute_layout found={0};
    uint32_t page=0,min=0,max=0,width=0,count=0,id=0;
    uint32_t usages[16];unsigned num=0,depth=0,mouse_depth=0,bits=0;
    uint32_t usage_min=0,usage_max=0;bool have_range=false,have_min=false,negative_min=false,has_input=false;
    if(!d||!out||!n||n>256)return false;
    for(size_t off=0;off<n;){
        unsigned p=d[off++],bytes=p&3u,type=(p>>2)&3u,tag=p>>4;
        if(p==0xfe)return false;
        if(bytes==3)bytes=4;
        if(bytes>n-off)return false;
        uint32_t v=0;
        for(unsigned i=0;i<bytes;i++)v|=(uint32_t)d[off++]<<(8*i);
        if(type==1){
            switch(tag){
            case 0:page=v;break;
            case 1:min=v;have_min=true;negative_min=bytes&&(v&(UINT32_C(1)<<(bytes*8-1)));break;
            case 2:max=v;break;
            case 7:width=v;break;
            case 8:if(!v||v>255||(has_input&&v!=found.report_id))return false;id=v;break;
            case 9:count=v;break;
            case 10:case 11:return false; /* global push/pop unsupported */
            default:break;
            }
        }else if(type==2){
            if(tag==0){if(num>=16||v>65535)return false;usages[num++]=v;}
            else if(tag==1){usage_min=v;have_range=false;}
            else if(tag==2){usage_max=v;have_range=true;}
            else if(tag==10)return false; /* local delimiter */
        }else if(type==0){
            if(tag==10){
                if(depth>=16)return false;
                ++depth;
                if(v==1&&page==1&&num==1&&(usages[0]==1||usages[0]==2)){
                    if(mouse_depth)return false;
                    mouse_depth=depth;
                }
            }else if(tag==12){
                if(!depth)return false;
                if(depth==mouse_depth)mouse_depth=0;
                --depth;
            }else if(tag==8){
                if(!width||width>32||!count||count>64||width*count>512)return false;
                if(!has_input){found.report_id=(uint8_t)id;bits=id?8:0;has_input=true;}
                if(id!=found.report_id||bits+width*count>512)return false;
                if(mouse_depth&&(v&7u)==2){
                    for(unsigned j=0;j<count;j++){
                        uint32_t usage=j<num?usages[j]:have_range&&usage_min<=usage_max&&j<=usage_max-usage_min?usage_min+j:UINT32_MAX;
                        unsigned bit=bits+j*width;
                        if(page==1&&(usage==0x30||usage==0x31)){
                            struct hid_absolute_axis *a=usage==0x30?&found.x:&found.y;
                            if(a->width||!have_min||negative_min||width>16||max<=min||max>65535||max>=(UINT32_C(1)<<width))return false;
                            *a=(struct hid_absolute_axis){(uint16_t)bit,(uint16_t)min,(uint16_t)max,(uint8_t)width};
                        }else if(page==9&&(usage==1||usage==2)){
                            if(width!=1||!have_min||negative_min||min!=0||max!=1)return false;
                            if(usage==1){if(found.has_left)return false;found.left=(uint16_t)bit;found.has_left=true;}
                            else{if(found.has_right)return false;found.right=(uint16_t)bit;found.has_right=true;}
                        }
                    }
                }
                bits+=width*count;
            }
            num=0;have_range=false;usage_min=usage_max=0;
        }
    }
    if(depth||!found.x.width||!found.y.width||!found.has_left||!found.has_right||!bits)return false;
    found.bits=(uint16_t)bits;*out=found;return true;
}
static inline uint32_t hid_absolute_bits(const uint8_t *report,unsigned bit,unsigned width){
    uint32_t out=0;
    for(unsigned i=0;i<width;i++)out|=(uint32_t)((report[(bit+i)/8]>>((bit+i)%8))&1u)<<i;
    return out;
}
static inline bool hid_absolute_decode(const struct hid_absolute_layout *l,const uint8_t *r,size_t n,
                                      unsigned *x,unsigned *y,unsigned *buttons){
    if(!l||!r||!x||!y||!buttons||!l->bits||n>(size_t)64||n*8<l->bits||
       !l->x.width||!l->y.width||l->x.width>16||l->y.width>16||
       l->x.bit+l->x.width>l->bits||l->y.bit+l->y.width>l->bits||
       !l->has_left||!l->has_right||l->left>=l->bits||l->right>=l->bits||
       l->x.maximum<=l->x.minimum||l->y.maximum<=l->y.minimum||
       (l->report_id&&r[0]!=l->report_id))return false;
    uint32_t a=hid_absolute_bits(r,l->x.bit,l->x.width),b=hid_absolute_bits(r,l->y.bit,l->y.width);
    if(a<l->x.minimum||a>l->x.maximum||b<l->y.minimum||b>l->y.maximum)return false;
    *x=(unsigned)((a-l->x.minimum)*UINT32_C(32767)/(l->x.maximum-l->x.minimum));
    *y=(unsigned)((b-l->y.minimum)*UINT32_C(32767)/(l->y.maximum-l->y.minimum));
    *buttons=hid_absolute_bits(r,l->left,1)|(hid_absolute_bits(r,l->right,1)<<1);
    return true;
}
#endif
