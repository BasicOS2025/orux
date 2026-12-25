/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/wayland_viewport.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
int main(void){
    struct orux_vp_state s={0};struct orux_vp_geometry g;
    assert(orux_vp_resolve(&s,800,600,1,&g)==ORUX_VP_OK&&g.width==800*256&&g.logical_width==800);
    assert(orux_vp_resolve(&s,1600,1200,2,&g)==ORUX_VP_OK&&g.logical_width==800&&g.logical_height==600);
    assert(orux_vp_source(&s,128,256,512,768));
    assert(orux_vp_resolve(&s,8,8,2,&g)==ORUX_VP_OK&&g.x==256&&g.y==512&&g.width==1024&&g.logical_width==2&&g.logical_height==3);
    assert(orux_vp_source(&s,128,128,384,384));
    assert(orux_vp_resolve(&s,8,8,2,&g)==ORUX_VP_BAD_SIZE);
    assert(orux_vp_destination(&s,20,30));
    assert(orux_vp_resolve(&s,8,8,2,&g)==ORUX_VP_OK&&g.x==256&&g.width==768&&g.logical_width==20&&g.logical_height==30);
    assert(orux_vp_source(&s,16*256,0,256,256));
    assert(orux_vp_resolve(&s,8,8,1,&g)==ORUX_VP_OUT_OF_BUFFER);
    assert(orux_vp_source(&s,INT32_MAX,0,INT32_MAX,256));
    assert(orux_vp_resolve(&s,4096,4096,4,&g)==ORUX_VP_OUT_OF_BUFFER);
    assert(!orux_vp_source(&s,-256,0,-256,-256)&&!orux_vp_source(&s,0,0,0,256));
    assert(!orux_vp_destination(&s,-1,20)&&!orux_vp_destination(&s,0,20));
    assert(orux_vp_source(&s,-256,-256,-256,-256));
    assert(orux_vp_destination(&s,-1,-1));
    assert(orux_vp_resolve(&s,8,8,2,&g)==ORUX_VP_OK&&g.logical_width==4);
    assert(orux_vp_resolve(&s,7,8,2,&g)==ORUX_VP_BAD_SIZE);
    puts("WAYLAND_VIEWPORT_GEOMETRY_OK");
}
