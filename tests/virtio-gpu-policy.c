/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../src/virtio-gpu-policy.h"
int main(void){
    assert(vgpu_range(4096,4080,16));assert(!vgpu_range(4096,4080,17));assert(!vgpu_range(4096,4096,1));
    assert(!vgpu_range(4096,UINT64_MAX,2));assert(!vgpu_range(4096,0,0));
    assert(vgpu_bar_range(0xfe000000,16384));assert(!vgpu_bar_range(UINT64_C(0x100000000),16384));
    assert(!vgpu_bar_range(0x1100000,16384));assert(!vgpu_bar_range(0xfe000001,16384));
    assert(!vgpu_bar_range(0xfe000000,0));assert(!vgpu_bar_range(0xfe000000,12288));
    assert(!vgpu_bar_range(0xfe000000,2097152));assert(!vgpu_bar_range(UINT64_MAX-4095,4096));
    assert(!vgpu_bar_range(UINT64_C(0x800000000000),4096));
    assert(vgpu_rect(1024,768,0,0,1024,768));assert(vgpu_rect(1024,768,1023,767,1,1));
    assert(!vgpu_rect(1024,768,1023,767,2,1));assert(!vgpu_rect(1024,768,0,0,UINT32_MAX,768));
    assert(!vgpu_rect(1024,768,0,0,0,768));assert(!vgpu_rect(1024,768,0,768,1,1));
    assert(vgpu_dma32(0x100000,3*1024*1024,4));assert(vgpu_dma32(UINT32_MAX-3,4,4));
    assert(!vgpu_dma32(UINT32_MAX-3,5,4));assert(!vgpu_dma32(0x100001,16,16));assert(!vgpu_dma32(0,16,16));
    assert(!vgpu_dma32(0x100000,0,4));assert(!vgpu_dma32(0x100000,4,3));
    puts("VIRTIO_GPU_POLICY_HOST_OK");
}
