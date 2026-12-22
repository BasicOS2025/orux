/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/userns.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    struct orux_userns ns={0};
    assert(orux_ns_id(&ns,false,1000)==1000);assert(orux_ns_newnet(&ns)==-1);
    assert(!orux_ns_new(&ns,1000,1000));assert(orux_ns_id(&ns,false,1000)==65534);
    assert(orux_ns_map(&ns,false,(const uint8_t*)"0 0 1",5)==-1);
    assert(orux_ns_map(&ns,true,(const uint8_t*)"0 1000 1",8)==-1);
    assert(!orux_ns_map(&ns,false,(const uint8_t*)"0 1000 1",8));
    assert(!orux_ns_deny_groups(&ns,(const uint8_t*)"deny\n",5));
    assert(!orux_ns_map(&ns,true,(const uint8_t*)"0 1000 1",8));
    assert(orux_ns_id(&ns,false,1000)==0&&orux_ns_id(&ns,true,1000)==0);
    assert(orux_ns_map(&ns,false,(const uint8_t*)"1 1000 1",8)==-1);
    assert(!orux_ns_newnet(&ns));assert(!orux_ns_caps(&ns,0,0));
    assert(orux_ns_caps(&ns,ORUX_NS_ADMIN,ORUX_NS_ADMIN)==-1);
    assert(!orux_ns_new(&ns,1000,1000));assert(ns.network_isolated&&ns.parent_uid==0);
    puts("USERNS_MAP_OK");
}
