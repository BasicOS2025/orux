/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"
#include <cpuid.h>
#include "gpu-pci.h"
#include "gpu-intel-identify.h"

static bool bga, boot_display, wifi_controller, bluetooth_controller;
uint32_t pci_find_class(uint32_t class_code,uint32_t mask) {
    for (uint32_t slot=0;slot<65536;++slot) {
        uint32_t device=slot<<8;
        if ((pci_read(device,0)&65535)==65535) continue;
        if (((pci_read(device,8)>>8)&mask)==class_code) return device;
    }
    return UINT32_MAX;
}
#ifdef __x86_64__
extern uint64_t pml4[512];
static uint64_t mmio_tables[8][512] __attribute__((aligned(4096)));
static unsigned tables_used;

static uint64_t *page_table(uint64_t *parent,unsigned index) {
    uint64_t entry=parent[index];
    if (entry&1) return entry&0x80?NULL:(void *)(uintptr_t)(entry&0x000ffffffffff000ull);
    if (tables_used==sizeof(mmio_tables)/sizeof(*mmio_tables)) return NULL;
    uint64_t *table=mmio_tables[tables_used++];
    parent[index]=(uintptr_t)table|3;
    return table;
}
static bool map_mmio_page(uint64_t address) {
    uint64_t *directory=page_table(pml4,(unsigned)(address>>39)&511);
    if (!directory) return false;
    uint64_t *table=page_table(directory,(unsigned)(address>>30)&511);
    if (!table) return false;
    unsigned index=(unsigned)(address>>21)&511;
    table[index]=address|0x9b; /* Present, writable, uncached 2 MiB page. */
    __asm__ volatile("invlpg (%0)" :: "r"((uintptr_t)address) : "memory");
    return true;
}
#endif
void *hardware_mmio(uint64_t address,unsigned span) {
    if (!span||address<0x100000u||address>UINTPTR_MAX-(span-1)) return NULL;
#ifdef __x86_64__
    uint64_t end=address+span-1;
    if (end>=0x800000000000ull) return NULL;
    for (uint64_t page=address&~0x1fffffull;page<=end;page+=0x200000)
        if (page>=0x100000000ull&&!map_mmio_page(page)) return NULL;
#endif
    return (void *)(uintptr_t)address;
}
static uint16_t dispi_read(uint16_t reg) { outw(0x1ce,reg); return inw(0x1cf); }
static void dispi_write(uint16_t reg,uint16_t value) { outw(0x1ce,reg); outw(0x1cf,value); }
struct framebuffer gpu_init(struct framebuffer display) {
    boot_display=display.base!=NULL;
    uint32_t device=pci_find(0x1234,0x1111);
    if (device==UINT32_MAX) return display;
    uint32_t address=pci_read(device,0x10)&~15u;
    if (address<0x1000000u||address>UINT32_MAX-4*1024*1024u) return display;
    uint16_t id=dispi_read(0);
    if (id<0xb0c2||id>0xb0c5) return display;
    pci_write(device,4,(pci_read(device,4)&0xffff)|2);
    unsigned width=display.base?display.width:1024, height=display.base?display.height:768;
    if (!width||!height||width>1024||height>768) return display;
    dispi_write(4,0);
    dispi_write(1,(uint16_t)width); dispi_write(2,(uint16_t)height);
    dispi_write(3,32); dispi_write(6,(uint16_t)width);
    dispi_write(8,0); dispi_write(9,0);
    dispi_write(4,0x41);
    if (dispi_read(1)!=width||dispi_read(2)!=height||dispi_read(3)!=32) return display;
    uint16_t stride=dispi_read(6);
    if (stride<width||stride>1024) return display;
    bga=true;
    return (struct framebuffer){(void *)(uintptr_t)address,stride,width,height};
}
void hardware_scan(void) {
    for (uint32_t slot=0;slot<65536;++slot) {
        uint32_t dev=slot<<8;
        if ((pci_read(dev,0)&65535)==65535) continue;
        uint32_t cls=pci_read(dev,8)>>16;
        if (cls==0x0280||cls==0x0d20||cls==0x0d21) wifi_controller=true;
        if (cls==0x0d11) bluetooth_controller=true;
    }
}
const char *gpu_name(void) {
    return svga2d_active()?"VMware/VMSVGA 2D FIFO":bga?"Bochs/QEMU BGA":boot_display?tr("GRUB görüntü belleği","GRUB framebuffer"):tr("Görüntü aygıtı yok","No display device");
}
const char *wifi_name(void) {
    return wifi_controller?tr("PCI ağ denetleyicisi algılandı","PCI network controller detected"):
                           tr("PCI kablosuz aygıtı bulunamadı","No PCI wireless device found");
}
const char *bluetooth_name(void) {
    unsigned detected=usb_bluetooth_status();
    if (detected==2) return tr("USB HCI denetleyicisi yanıt verdi","USB HCI controller responded");
    if (detected||bluetooth_controller) return tr("Denetleyici algılandı","Controller detected");
    return tr("Aygıt bulunamadı","No device found");
}

const char *cpu_name(void) {
    static char name[49];
    if (name[0]) return name;
    unsigned a,b,c,d;
    if (__get_cpuid_max(0x80000000,NULL)>=0x80000004) {
        for (unsigned i=0;i<3;++i) {
            __cpuid(0x80000002+i,a,b,c,d);
            unsigned words[]={a,b,c,d};
            memcpy(name+16*i,words,sizeof(words));
        }
        const char *start=name;
        while (*start==' ') ++start;
        memmove(name,start,strlen(start)+1);
    }
    if (!name[0]&&__get_cpuid_max(0,NULL)) {
        __cpuid(0,a,b,c,d);
        unsigned words[]={b,d,c};
        memcpy(name,words,sizeof(words));
    }
    return name[0]?name:"x86";
}

void hardware_delay(unsigned milliseconds) {
    uint8_t speaker=inb(0x61);
    while (milliseconds) {
        unsigned chunk=milliseconds>50?50:milliseconds;
        milliseconds-=chunk;
        uint16_t cycles=(uint16_t)(chunk*1193);
        outb(0x61,speaker&~3u);
        outb(0x43,0xb0);
        outb(0x42,(uint8_t)cycles); outb(0x42,(uint8_t)(cycles>>8));
        outb(0x61,(speaker&~2u)|1);
        for (unsigned i=0;i<1000000&&!(inb(0x61)&0x20);++i) relax();
    }
    outb(0x61,speaker);
}


/* Read only PCI configuration headers. The exact IDs help locate a native
 * driver/firmware port; a Windows INF or Linux .ko is not executable here. */
static void driver_hex(uint32_t value,unsigned digits) {
    static const char hex[]="0123456789ABCDEF";
    for (unsigned i=digits;i;i--) printn(hex+((value>>((i-1)*4))&15),1);
}
void hardware_driver_ids(void) {
    for (uint32_t slot=0;slot<65536;++slot) {
        uint32_t dev=slot<<8,id=pci_read(dev,0);
        if ((id&65535)==65535) continue;
        uint32_t cls=pci_read(dev,8)>>8;
        unsigned major=cls>>16;
        if (!(major==1||major==2||major==3||major==4||major==0x0c||major==0x0d)) continue;
        print("PCI\\VEN_"); driver_hex(id&65535,4); print("&DEV_"); driver_hex(id>>16,4);
        if ((pci_read(dev,0x0c)>>16&0x7f)==0) {
            uint32_t sub=pci_read(dev,0x2c);
            print("&SUBSYS_"); driver_hex(sub>>16,4); driver_hex(sub&65535,4);
        }
        print(" | Linux PCI ID "); driver_hex(id&65535,4); print(":"); driver_hex(id>>16,4);
        print(" class "); driver_hex(cls,6); print("\n");
    }
    print("Use hardware-specific native driver ports. Foreign .sys/.ko loading is unsupported.\n");
}

/* Inventory only: no GPU binding, BAR sizing writes, MMIO, DMA or firmware
 * loading. Clearly separate a detected vendor from the active scanout. */
void hardware_gpu_inventory(void){
    print("GPU_ACTIVE_BACKEND ");print(gpu_name());print("\n");
    if(virtio_gpu_active())print("GPU_SECONDARY_BACKEND VirtIO-GPU 2D CPU canvas mirror (no 3D acceleration)\n");
    unsigned count=0;
    for(uint32_t slot=0;slot<65536;++slot){
        uint32_t dev=slot<<8,id=pci_read(dev,0);
        if((id&65535)==65535)continue;
        uint32_t cls=pci_read(dev,8)>>8;
        if(!gpu_pci_display(cls))continue;
        ++count;
        enum gpu_pci_vendor v=gpu_pci_vendor_for((uint16_t)id);
        const char *name=v==GPU_PCI_NVIDIA?"NVIDIA":v==GPU_PCI_AMD?"AMD":v==GPU_PCI_INTEL?"Intel":v==GPU_PCI_VIRTUAL?"Virtual":"Other";
        print("GPU_DEVICE ");driver_hex(slot>>8,2);print(":");driver_hex((slot>>3)&31,2);print(".");driver_hex(slot&7,1);
        print(" id=");driver_hex(id&65535,4);print(":");driver_hex(id>>16,4);print(" class=");driver_hex(cls,6);
        print(" vendor=");print(name);
        if(v==GPU_PCI_INTEL){unsigned c=intel_gpu_upstream_candidates((uint16_t)id,(uint16_t)(id>>16),cls);
            print(" upstream_reference=");print(c==3?"i915+xe":c==1?"i915":c==2?"xe":"unlisted");}
        print(svga2d_active()&&id==UINT32_C(0x040515ad)?" native_acceleration=virtual_2d_fifo\n":" native_acceleration=unverified\n");
        if((pci_read(dev,0x0c)>>16&0x7f)!=0)continue;
        uint32_t sub=pci_read(dev,0x2c);print("GPU_SUBSYSTEM ");driver_hex(sub&65535,4);print(":");driver_hex(sub>>16,4);print("\n");
        for(unsigned i=0;i<6;){
            uint32_t low=pci_read(dev,0x10+i*4),high=i+1<6?pci_read(dev,0x14+i*4):0;
            struct gpu_pci_bar b=gpu_pci_decode_bar(low,high,6-i);
            if(b.kind!=GPU_BAR_UNASSIGNED){
                print("GPU_BAR index=");number(i);print(" kind=");print(b.kind==GPU_BAR_IO?"io":b.kind==GPU_BAR_MEMORY32?"mem32":b.kind==GPU_BAR_MEMORY64?"mem64":"unsupported");
                print(" base=");driver_hex((uint32_t)(b.base>>32),8);driver_hex((uint32_t)b.base,8);
                print(" prefetch=");number(b.prefetch);print(" size=unknown ownership=not-probed\n");
            }
            i+=b.slots;
        }
    }
    print("GPU_INVENTORY_COUNT ");number(count);print((virtio_gpu_active()||svga2d_active())?"; inventory only (active backend above)\n":"; detection only, no native GPU initialization\n");
}
