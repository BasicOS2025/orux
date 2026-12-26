/* SPDX-License-Identifier: GPL-2.0-only */
#include "drives.h"
#include "exfat.h"
#include "ntfs.h"

static const struct block_device *device;
static bool ntfs;
struct entry {
    struct drive_item item;
    union { struct exfat_node ex; struct ntfs_file nt; };
};
static struct entry folders[32],page[16];
static unsigned depth,count,first;
static bool read_block(uint64_t sector,uint8_t *out) {
    return sector<device->sectors&&device->transfer(device->unit,sector,out,false);
}
static bool partition(uint64_t start,uint64_t size) {
    uint8_t block[512];
    if (!size||start>=device->sectors||size>device->sectors-start||!read_block(start,block)) return false;
    if (!memcmp(block+3,"NTFS    ",8)) {
        if (!ntfs_mount(device,start,size)) return false;
        ntfs=true;
        folders[0].nt.number=5;
        return true;
    }
    if (memcmp(block+3,"EXFAT   ",8)||start>UINT32_MAX) return false;
    exfat_external(true);
    bool ok=exfat_mount(start,size>UINT32_MAX?UINT32_MAX:size,read_block,NULL,NULL);
    if (ok) folders[0].ex=*exfat_root();
    exfat_external(false);
    ntfs=false;
    return ok;
}
bool drive_open(unsigned index) {
    uint8_t mbr[512];
    ntfs_unmount();
    depth=count=0; first=UINT32_MAX;
    device=disk_device(index);
    if (!device||!read_block(0,mbr)) return false;
    if (partition(0,device->sectors)) return true;
    if (le16(mbr+510)!=0xaa55) return false;
    for (unsigned i=446;i<510;i+=16)
        if (mbr[i+4]==7&&partition(le32(mbr+i+8),le32(mbr+i+12))) return true;
    if (mbr[450]==0xee&&read_block(1,mbr)&&!memcmp(mbr,"EFI PART",8)&&le32(mbr+84)==128) {
        uint64_t table=disk_le64(mbr+72);
        unsigned entries=le32(mbr+80);
        if (table>=device->sectors||entries>4096) return false;
        for (unsigned i=0;i<entries;i++) {
            if (!(i%4)&&!read_block(table+i/4,mbr)) return false;
            uint8_t *entry=mbr+128*(i%4);
            uint64_t start=disk_le64(entry+32),end=disk_le64(entry+40);
            if (start&&end>=start&&partition(start,end-start+1)) return true;
        }
    }
    return false;
}
const char *drive_type(void) { return ntfs?"NTFS":"exFAT"; }
static void fill(unsigned offset) {
    uint64_t cursor=0;
    uint32_t id=0;
    count=0; first=offset;
    if (!ntfs) exfat_external(true);
    while (count<16) {
        struct entry *e=&page[count];
        if (ntfs) {
            if (!ntfs_next(folders[depth].nt.number,&id,&e->nt)) break;
            strcopy(e->item.name,e->nt.name,sizeof(e->item.name));
            e->item.directory=e->nt.directory;
            e->item.length=e->nt.length;
        } else {
            if (!exfat_entry(&folders[depth].ex,&cursor,&e->ex,e->item.name)) break;
            e->item.directory=e->ex.directory;
            e->item.length=e->ex.length;
        }
        if (offset) --offset;
        else ++count;
    }
    if (!ntfs) exfat_external(false);
}
const struct drive_item *drive_at(unsigned index) {
    if (index<first||index-first>=16||first==UINT32_MAX) fill(index);
    return index-first<count?&page[index-first].item:NULL;
}
bool drive_enter(unsigned index) {
    const struct drive_item *item=drive_at(index);
    if (!item||!item->directory||depth+1>=32) return false;
    folders[++depth]=page[index-first];
    first=UINT32_MAX;
    return true;
}
bool drive_up(void) {
    if (!depth) return false;
    --depth; first=UINT32_MAX;
    return true;
}
bool drive_read(unsigned index,size_t offset,void *out,size_t size) {
    const struct drive_item *item=drive_at(index);
    if (!item||item->directory) return false;
    if (ntfs) return ntfs_read(&page[index-first].nt,offset,out,size);
    exfat_external(true);
    bool ok=exfat_read(&page[index-first].ex,offset,out,size);
    exfat_external(false);
    return ok;
}
bool drive_replace(unsigned index,const void *data,size_t size) {
    return ntfs&&drive_at(index)&&ntfs_replace(&page[index-first].nt,data,size);
}
