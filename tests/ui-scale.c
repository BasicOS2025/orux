/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/ui_scale.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void){
    /* Real panel extents and logical pointer hit rectangle are unchanged. */
    assert(ui_scaled_edge(284,1024,800)==364);
    assert(ui_scaled_edge(516,1024,800)==661);
    assert(ui_scaled_edge(552,768,600)==707);
    assert(ui_scaled_edge(600,768,600)==768);
    assert(364*800/1024==284&&660*800/1024==515&&661*800/1024==516);
    /* Pixel centers, identity and clamp. */
    struct ui_scale_axis edge=ui_scale_sample_axis(0,2,3);
    assert(edge.lo==0&&edge.weight==0);
    edge=ui_scale_sample_axis(2,2,3);assert(edge.lo==1&&edge.hi==1&&edge.weight==0);
    edge=ui_scale_sample_axis(1,2,3);assert(edge.lo==0&&edge.hi==1&&edge.weight==128);
    uint8_t source[24]={0,0,0,255,255,0,0,255,0x99,0x99,0x99,0x99,
                         0,255,0,255,0,0,255,255,0x99,0x99,0x99,0x99};
    uint32_t dst[9]={0};
    struct ui_scale_axis map[3];
    assert(ui_scale_bgra_cache(source,2,2,12,false,dst,3,3,map));
    assert(dst[0]==0xff000000u&&dst[2]==0xff0000ffu&&dst[6]==0xff00ff00u&&dst[8]==0xffff0000u);
    assert(dst[4]==0xff404040u);
    assert(!ui_scale_bgra_cache(source,2,2,12,false,dst,3,3,map));
    uint32_t exact[4]={0};
    assert(ui_scale_bgra_cache(source,2,2,12,false,exact,2,2,map));
    assert(exact[0]==0xff000000u&&exact[1]==0xff0000ffu&&exact[2]==0xff00ff00u&&exact[3]==0xffff0000u);
    /* Transparent premultiplied red edge must not darken, or unpremultiply. */
    uint8_t alpha[8]={0,0,0,0,0,0,255,255};
    uint32_t rgba[3]={0};
    assert(ui_scale_bgra_cache(alpha,2,1,8,false,rgba,3,1,map));
    assert(rgba[0]==0&&rgba[1]==0x80800000u&&rgba[2]==0xffff0000u);
    assert(ui_mix_premul(0,0xffffffffu,128)==0x80808080u);
    uint8_t xrgb[4]={0x11,0x22,0x33,0};
    uint32_t opaque=0;
    assert(ui_scale_bgra_cache(xrgb,1,1,4,true,&opaque,1,1,map)&&opaque==0xff332211u);
    uint32_t crop[2]={0};
    assert(ui_scale_bgra_rect_cache(source,2,2,12,false,256,0,256,512,crop,1,2,map));
    assert(crop[0]==0xff0000ffu&&crop[1]==0xffff0000u);
    assert(!ui_scale_bgra_rect_cache(source,2,2,12,false,256,0,256,512,crop,1,2,map));
    uint32_t half=0;
    assert(ui_scale_bgra_rect_cache(alpha,2,1,8,false,128,0,256,256,&half,1,1,map)&&half==0x80800000u);
    assert(!ui_scale_bgra_rect_cache(source,2,2,12,false,UINT32_MAX,0,512,256,crop,1,2,map));
    assert(crop[0]==0xff0000ffu&&crop[1]==0xffff0000u);
    uint32_t red_only[3]={0};
    assert(ui_scale_bgra_rect_cache(alpha,2,1,8,false,256,0,256,256,red_only,3,1,map));
    assert(red_only[0]==0xffff0000u&&red_only[1]==0xffff0000u&&red_only[2]==0xffff0000u);
    /* Ordinary toplevels retain old nearest-neighbor samples, including
       odd source strides, unaligned BGRA, alpha, force and no-op frames. */
    uint8_t test_storage[1+5*29];uint8_t *test=test_storage+1;
    uint32_t nearest[7*6],reference[7*6];struct ui_scale_axis nearest_map[7];
    for(unsigned i=0;i<sizeof test_storage;i++)test_storage[i]=(uint8_t)(i*31u+7u);
    const unsigned dims[][4]={{7,5,7,6},{6,5,7,6},{5,3,2,2},{1,1,7,6},{7,5,7,5}};
    for(unsigned n=0;n<sizeof dims/sizeof dims[0];n++)for(unsigned op=0;op<2;op++){
        unsigned sw=dims[n][0],sh=dims[n][1],dw=dims[n][2],dh=dims[n][3];
        for(unsigned y=0;y<dh;y++)for(unsigned x=0;x<dw;x++)
            reference[y*dw+x]=ui_bgra_pixel(test+(y*sh/dh)*29+(x*sw/dw)*4,op!=0);
        memset(nearest,0x5a,sizeof nearest);
        assert(ui_scale_bgra_nearest_cache(test,sw,sh,29,op!=0,nearest,dw,dh,nearest_map,true));
        assert(!memcmp(nearest,reference,dw*dh*4));
        assert(!ui_scale_bgra_nearest_cache(test,sw,sh,29,op!=0,nearest,dw,dh,nearest_map,false));
        assert(ui_scale_bgra_nearest_cache(test,sw,sh,29,op!=0,nearest,dw,dh,nearest_map,true));
        test[0]^=1;
        assert(ui_scale_bgra_nearest_cache(test,sw,sh,29,op!=0,nearest,dw,dh,nearest_map,false));
        assert(nearest[0]==ui_bgra_pixel(test,op!=0));
        test[0]^=1;
    }
    assert(!ui_scale_bgra_nearest_cache(test,7,5,27,false,nearest,7,5,nearest_map,false));
    puts("UI_NEAREST_EXACT_CACHE_OK");
    puts("UI_VIEWPORT_FRACTIONAL_CROP_OK");
    puts("UI_BILINEAR_PREMULTIPLIED_OK");
}
