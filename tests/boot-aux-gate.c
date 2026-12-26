/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/boot-aux-gate.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 assert(boot_aux_long_quantum(true,false));
 assert(!boot_aux_long_quantum(true,true));
 assert(!boot_aux_long_quantum(false,false));
 assert(!boot_aux_long_quantum(false,true));
 struct boot_aux_gate g={0};
 assert(!boot_aux_hold(&g,true,false,true,0,false)&&!g.started);
 assert(!boot_aux_hold(&g,true,false,true,180000,false)&&!g.started);
 assert(boot_aux_hold(&g,true,true,true,180001,false)&&g.deadline==225001);
 assert(boot_aux_hold(&g,true,false,true,225000,true)&&g.deadline==240001);
 assert(boot_aux_hold(&g,true,true,true,240000,true)&&g.deadline==240001);
 assert(!boot_aux_hold(&g,true,true,true,240001,true)&&g.released);
 assert(!boot_aux_hold(&g,true,true,true,1000000,false));
 assert(!boot_aux_hold(&g,false,true,false,0,false)&&!g.started&&!g.released);
 assert(boot_aux_hold(&g,true,true,true,0,true)&&g.deadline==60000);
 assert(!boot_aux_hold(&g,true,true,false,0,true)&&g.released);
 assert(!boot_aux_hold(&g,true,true,true,1,true));
 assert(!boot_aux_hold(&g,false,false,false,0,false));
 assert(boot_aux_hold(&g,true,true,true,UINT64_MAX-1,true));
 assert(!boot_aux_hold(&g,true,true,true,UINT64_MAX,true));
 puts("BOOT_AUX_WATCHDOG_FROM_SPAWN_OK");return 0;
}
