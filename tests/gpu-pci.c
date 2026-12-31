/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/gpu-pci.h"
int main(void){
    assert(gpu_pci_display(0x030000)&&gpu_pci_display(0x030200)&&!gpu_pci_display(0x040300));
    assert(gpu_pci_vendor_for(0x10de)==GPU_PCI_NVIDIA&&gpu_pci_vendor_for(0x1002)==GPU_PCI_AMD&&gpu_pci_vendor_for(0x8086)==GPU_PCI_INTEL);
    assert(gpu_pci_vendor_for(0x1af4)==GPU_PCI_VIRTUAL&&gpu_pci_vendor_for(0xffff)==GPU_PCI_OTHER);
    struct gpu_pci_bar b=gpu_pci_decode_bar(0xf0000008,0,6);assert(b.kind==GPU_BAR_MEMORY32&&b.base==0xf0000000&&b.prefetch&&b.slots==1);
    b=gpu_pci_decode_bar(0x8000000c,0x00000012,2);assert(b.kind==GPU_BAR_MEMORY64&&b.base==UINT64_C(0x1280000000)&&b.slots==2&&b.prefetch);
    b=gpu_pci_decode_bar(4,0,2);assert(b.kind==GPU_BAR_UNASSIGNED&&b.slots==2);
    b=gpu_pci_decode_bar(0x1234c004,1,1);assert(b.kind==GPU_BAR_UNSUPPORTED&&b.slots==1);
    b=gpu_pci_decode_bar(0xc001,0,1);assert(b.kind==GPU_BAR_IO&&b.base==0xc000);
    b=gpu_pci_decode_bar(0xffffffff,0xffffffff,1);assert(b.kind==GPU_BAR_UNASSIGNED);
    b=gpu_pci_decode_bar(0,0,1);assert(b.kind==GPU_BAR_UNASSIGNED);
    b=gpu_pci_decode_bar(2,0,1);assert(b.kind==GPU_BAR_UNSUPPORTED);
    puts("GPU_PCI_READONLY_POLICY_OK");return 0;
}
