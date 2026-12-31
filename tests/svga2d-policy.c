/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/svga2d-policy.h"
int main(void){
    assert(svga2d_bar(0xfd000000,0x1000000,0x10000000));assert(svga2d_bar(0xe0000000,0x8000000,0x10000000));
    assert(!svga2d_bar(0x100000,0x10000,0x10000000));assert(!svga2d_bar(0xfd000000,0,0x10000000));assert(!svga2d_bar(0xfd000001,0x10000,0x10000000));
    assert(svga2d_io_bar(0xc060,16));assert(!svga2d_io_bar(0xc061,16));assert(!svga2d_io_bar(0x10000,16));assert(!svga2d_io_bar(0xc060,4));
    assert(svga2d_rect(1024,768,960,704,64,64));assert(!svga2d_rect(1024,768,961,704,64,64));assert(!svga2d_rect(1024,768,0,0,0,1));
    assert(svga2d_fifo_range(16,65536,16,16));assert(!svga2d_fifo_range(16,65536,65536,16));assert(!svga2d_fifo_range(16,4096,16,16));
    assert(svga2d_fifo_empty_space(16,65536,65532,65532,1349));assert(!svga2d_fifo_empty_space(16,65536,16,20,1349));assert(!svga2d_fifo_empty_space(16,65536,16,16,65536));
    assert(svga2d_fifo_next(65532,16,65536)==16);assert(svga2d_fifo_next(16,16,65536)==20);
    assert(svga2d_known_id(0x90000000));assert(svga2d_known_id(0x90000002));
    assert(!svga2d_known_id(0));assert(!svga2d_known_id(0x90000003));
    assert(svga2d_reset_id_profile(0,0,0,0,1024,768,32,16,0xe0000000,0x10000000,0x200000,0xe0000000,1024,768,1024));
    assert(!svga2d_reset_id_profile(1,0,0,0,1024,768,32,16,0xe0000000,0x10000000,0x200000,0xe0000000,1024,768,1024));
    assert(!svga2d_reset_id_profile(0,1,0,0,1024,768,32,16,0xe0000000,0x10000000,0x200000,0xe0000000,1024,768,1024));
    assert(!svga2d_reset_id_profile(0,0,1,0,1024,768,32,16,0xe0000000,0x10000000,0x200000,0xe0000000,1024,768,1024));
    assert(!svga2d_reset_id_profile(0,0,0,1,1024,768,32,16,0xe0000000,0x10000000,0x200000,0xe0000000,1024,768,1024));
    assert(!svga2d_reset_id_profile(0,0,0,0,1024,768,24,16,0xe0000000,0x10000000,0x200000,0xe0000000,1024,768,1024));
    assert(!svga2d_reset_id_profile(0,0,0,0,1024,768,32,16,0xe0000000,0x10000000,0x10000,0xe0000000,1024,768,1024));
    assert(!svga2d_reset_id_profile(0,0,0,0,1024,768,32,16,0xe0000000,0x10000000,0x200000,0xe0100000,1024,768,1024));
    assert(!svga2d_reset_id_profile(0,0,0,0,1024,768,32,16,0xe0000000,0x10000000,0x200000,0xe0000000,1024,768,2048));
    unsigned pos=65532;for(unsigned i=0;i<1349;i++){pos=svga2d_fifo_next(pos,16,65536);assert(pos>=16&&pos<65536&&!(pos&3));}
    assert(pos==16+4*1348);puts("SVGA2D_POLICY_HOST_OK");
}
