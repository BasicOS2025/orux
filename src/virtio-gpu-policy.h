/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_VIRTIO_GPU_POLICY_H
#define BASICOS_VIRTIO_GPU_POLICY_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
/* Small conservative admission rules for the explicitly requested QEMU 2D
 * mirror. Protocol constants/geometry from OASIS VIRTIO 1.3, sections 4.1,
 * 2.7 and 5.7. All MMIO and DMA ownership checks remain driver-side. */
static inline bool vgpu_range(uint64_t size,uint64_t off,uint64_t len){
    return len&&off<=size&&len<=size-off;
}
static inline bool vgpu_bar_range(uint64_t base,uint64_t size){
    return size&&size<=UINT64_C(1048576)&&!(size&(size-1))&&!(base&(size-1))&&
        base>=UINT64_C(0xf0000000)&&base<=UINT64_MAX-size&&base+size<=UINT64_C(0x100000000); /* existing low PCI aperture only */
}
static inline bool vgpu_rect(unsigned width,unsigned height,unsigned x,unsigned y,unsigned w,unsigned h){
    return width&&height&&w&&h&&x<width&&y<height&&w<=width-x&&h<=height-y;
}
static inline bool vgpu_dma32(uintptr_t base,size_t len,unsigned align){
    return base&&len&&align&&!(align&(align-1))&&!(base&(align-1))&&base<=UINT32_MAX&&len-1<=UINT32_MAX-base;
}
#endif
