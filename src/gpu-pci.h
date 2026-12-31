/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_GPU_PCI_H
#define BASICOS_GPU_PCI_H
#include <stdbool.h>
#include <stdint.h>
enum gpu_pci_vendor { GPU_PCI_OTHER, GPU_PCI_NVIDIA, GPU_PCI_AMD, GPU_PCI_INTEL, GPU_PCI_VIRTUAL };
static inline enum gpu_pci_vendor gpu_pci_vendor_for(uint16_t vendor){
    switch(vendor){case 0x10de:return GPU_PCI_NVIDIA;case 0x1002:return GPU_PCI_AMD;case 0x8086:return GPU_PCI_INTEL;
    case 0x1234:case 0x80ee:case 0x15ad:case 0x1af4:return GPU_PCI_VIRTUAL;default:return GPU_PCI_OTHER;}
}
static inline bool gpu_pci_display(uint32_t cls){return (cls>>16)==3;}
enum gpu_pci_bar_kind { GPU_BAR_UNASSIGNED, GPU_BAR_IO, GPU_BAR_MEMORY32, GPU_BAR_MEMORY64, GPU_BAR_UNSUPPORTED };
struct gpu_pci_bar { enum gpu_pci_bar_kind kind; uint64_t base; unsigned slots; bool prefetch; };
/* Decode assigned configuration BAR values without writing sizing patterns,
 * enabling bus mastering or mapping memory. Size/ownership are unknown. */
static inline struct gpu_pci_bar gpu_pci_decode_bar(uint32_t low,uint32_t high,unsigned remaining){
    struct gpu_pci_bar b={GPU_BAR_UNASSIGNED,0,1,false};
    if(!remaining||low==UINT32_MAX)return b;
    if(low&1u){b.base=low&~UINT32_C(3);if(b.base)b.kind=GPU_BAR_IO;return b;}
    unsigned type=(low>>1)&3u;b.prefetch=(low&8u)!=0;
    if(type==2&&remaining>=2){b.slots=2;b.base=((uint64_t)high<<32)|(low&~UINT32_C(15));if(b.base)b.kind=GPU_BAR_MEMORY64;}
    else if(type==0){b.base=low&~UINT32_C(15);if(b.base)b.kind=GPU_BAR_MEMORY32;}
    else b.kind=GPU_BAR_UNSUPPORTED;
    return b;
}
#endif
