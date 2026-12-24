/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_STORAGE_H
#define ORUX_STORAGE_H
#include "os.h"

enum { DISK_SECTOR=512 };
struct block_device {
    uint64_t sectors;
    unsigned unit;
    const char *bus;
    char model[41];
    bool (*transfer)(unsigned unit,uint64_t lba,void *sector,bool write);
    bool (*flush)(unsigned unit);
    unsigned bulk_limit; /* 0: only single-sector transfer supported */
    bool (*read_many)(unsigned unit,uint64_t lba,void *out,unsigned count);
    uint32_t (*read_commands)(unsigned unit);
};
void *hardware_mmio(uint64_t address,unsigned span);
static inline volatile uint32_t *storage_mmio(uint32_t pci,unsigned bar,unsigned span) {
    uint32_t low=pci_read(pci,bar);
    if ((low&1)||low==UINT32_MAX) return NULL;
    uint64_t address=low&~15u;
    if ((low&6)==4) address|=(uint64_t)pci_read(pci,bar+4)<<32;
    void *mapped=hardware_mmio(address,span);
    if (!mapped) return NULL;
    pci_write(pci,4,(pci_read(pci,4)&0xffff)|6);
    return mapped;
}
static inline void disk_trim_model(char name[41]) {
    for (unsigned i=40;i&&name[i-1]==' ';--i) name[i-1]=0;
}
static inline uint64_t disk_le64(const uint8_t *data) {
    return (uint64_t)le32(data)|((uint64_t)le32(data+4)<<32);
}
const struct block_device *disk_device(unsigned index);
bool ahci_probe(unsigned port,struct block_device *disk);
bool usb_disk_probe(unsigned unit,struct block_device *disk);
bool nvme_probe(struct block_device *disk);
#endif
