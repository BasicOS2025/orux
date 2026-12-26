/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/ide-bm-prd.h"
int main(void){
    struct ide_bm_prd p[4];
    assert(ide_bm_prds(p,4,0x10000,131072)==2);
    assert(p[0].base==0x10000&&p[0].flags==0);
    assert(p[1].base==0x20000&&p[1].flags==0x80000000u);
    assert(ide_bm_prds(p,4,0x1fe00,1024)==2);
    assert(p[0].base==0x1fe00&&p[0].flags==512);
    assert(p[1].base==0x20000&&p[1].flags==(0x80000000u|512));
    assert(ide_bm_prds(p,4,0xfffffe00u,512)==1);
    assert(p[0].flags==(0x80000000u|512));
    assert(!ide_bm_prds(p,4,0xfffffe00u,1024));
    assert(!ide_bm_prds(p,4,0x100000000ull,512));
    assert(!ide_bm_prds(p,4,0x10001,512));
    assert(!ide_bm_prds(p,4,0x10000,1));
    assert(!ide_bm_prds(p,4,0x10000,0));
    assert(!ide_bm_prds(p,1,0x10000,131072));
    assert(ide_bm_table_valid(0x10fff0u,2));
    assert(!ide_bm_table_valid(0x10fff4u,2));
    assert(!ide_bm_table_valid(0x10fff1u,1));
    assert(!ide_bm_table_valid(0xffffffffu,2));
    assert(!ide_bm_table_valid(0x100000000ull,1));
    uint16_t w[256]={0};
    assert(!ide_bm_selected(w));
    w[49]=1u<<8; w[63]=7;
    assert(!ide_bm_selected(w));
    w[63]|=4u<<8; assert(ide_bm_selected(w));
    w[63]=7; w[88]=0x203f;assert(!ide_bm_selected(w));
    w[53]=4;assert(ide_bm_selected(w));
    w[88]=0x403f;assert(!ide_bm_selected(w));
    puts("IDE_BM_PRD_BOUNDARIES_MODE_OK");
}
