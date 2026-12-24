/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"
#include "ahci-bulk.h"

/* Read-ahead defaults to the measured faster 2 MiB setting; the build
 * may select the verified 4 MiB AHCI PRD limit. */
_Static_assert(ORUX_AHCI_BULK_SECTORS==4096||ORUX_AHCI_BULK_SECTORS==8192,"unsupported AHCI bulk size");
enum {
    PORT_COUNT=32, READ_AHEAD_SECTORS=ORUX_AHCI_BULK_SECTORS, LEGACY_READ_AHEAD_SECTORS=256, P_CLB=0, P_FB=2, P_IS=4, P_IE=5, P_CMD=6, P_TFD=8,
    P_SIG=9, P_SSTS=10, P_SERR=12, P_SACT=13, P_CI=14
};
struct command_header {
    uint32_t flags, bytes, table, table_high, reserved[4];
};
struct command_table {
    uint8_t fis[64], atapi[16], reserved[48];
    uint32_t data, data_high, unused, count;
};
struct ahci_dma {
    struct command_header headers[32] __attribute__((aligned(1024)));
    uint8_t fis[256] __attribute__((aligned(256)));
    struct command_table table __attribute__((aligned(128)));
};
static struct ahci_dma dma[PORT_COUNT];
/* Commands are synchronous; one shared 4 MiB DMA data area avoids reserving
 * 128 MiB across all 32 possible ports. The AHCI PRD byte-count
 * field can describe at most 4 MiB. The previous port's read-ahead
 * cache is invalidated before DMA can overwrite the buffer. */
static uint8_t ahci_data[READ_AHEAD_SECTORS*DISK_SECTOR] __attribute__((aligned(4096)));
static unsigned dma_owner=UINT32_MAX;
static struct { uint64_t sectors,start; unsigned count; } cache[PORT_COUNT];
static volatile uint32_t *hba;
static uint32_t active_ports;
static bool scanned, extended[PORT_COUNT];
static uint32_t read_commands[PORT_COUNT];
static bool max_read_reported[PORT_COUNT];
static uint32_t ahci_commands(unsigned i){return read_commands[i];}
static unsigned ahci_read_limit(unsigned i){return extended[i]?READ_AHEAD_SECTORS:LEGACY_READ_AHEAD_SECTORS;}

static bool wait_clear(volatile uint32_t *reg,uint32_t bits,unsigned milliseconds) {
    for (unsigned i=0;i<milliseconds;++i) {
        if (!(*reg&bits)) return true;
        hardware_delay(1);
    }
    return !(*reg&bits);
}
static void ahci_init(void) {
    if (scanned) return;
    scanned=true;
    uint32_t pci=pci_find_class(0x010601,0xffffff);
    if (pci==UINT32_MAX) return;
    hba=storage_mmio(pci,0x24,0x1100);
    if (!hba) return;
    if (hba[9]&1) {
        hba[10]=hba[10]|2;
        if (!wait_clear(hba+10,0x11,2000)) { hba=NULL; return; }
    }
    hba[1]=(hba[1]|(1u<<31))&~2u;
    active_ports=hba[3];
}
static volatile uint32_t *port_regs(unsigned port) {
    return hba+0x40+port*0x20;
}
static bool ahci_issue(unsigned index,uint8_t op,uint64_t lba,void *sector,bool write,unsigned count) {
    if (!(active_ports&(1u<<index))) return false;
    volatile uint32_t *p=port_regs(index);
    if (!wait_clear(p+P_TFD,0x88,500)||p[P_CI]||p[P_SACT]) return false;
    struct ahci_dma *buffer=&dma[index];
    struct command_table *table=&buffer->table;
    memset(table,0,sizeof(*table));
    uint8_t *fis=table->fis;
    fis[0]=0x27; fis[1]=0x80; fis[2]=op;
    fis[4]=(uint8_t)lba; fis[5]=(uint8_t)(lba>>8); fis[6]=(uint8_t)(lba>>16);
    fis[7]=0x40;
    if (extended[index]) {
        fis[8]=(uint8_t)(lba>>24); fis[9]=(uint8_t)(lba>>32); fis[10]=(uint8_t)(lba>>40);
    } else fis[7]|=(uint8_t)((lba>>24)&15);
    if (op==0x25||op==0x35||op==0xc8||op==0xca) {
        if(!count||count>ahci_read_limit(index))return false;
        fis[12]=(uint8_t)count;
        if(extended[index])fis[13]=(uint8_t)(count>>8);
        /* ATA28 encodes exactly 256 sectors with a zero low count byte. */
    }
    uint32_t flags=5|(write?1u<<6:0);
    if (sector) {
        /* A timed-out command on another port may still own the shared
         * DMA area. Never reuse it until that controller reports idle. */
        if(dma_owner<PORT_COUNT&&dma_owner!=index){
            volatile uint32_t *previous=port_regs(dma_owner);
            if(previous[P_CI]||previous[P_SACT])return false;
        }
        flags|=1u<<16;
        if(dma_owner<PORT_COUNT)cache[dma_owner].count=0;
        dma_owner=index;
        table->data=(uint32_t)(uintptr_t)ahci_data;
        table->count=count*DISK_SECTOR-1;
        if (write) memcpy(ahci_data,sector,DISK_SECTOR);
    }
    buffer->headers[0]=(struct command_header){.flags=flags,.table=(uint32_t)(uintptr_t)table};
    p[P_IS]=UINT32_MAX;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if(op==0x25||op==0xc8)++read_commands[index];
    p[P_CI]=1;
    for (unsigned ms=0;ms<2000;++ms) {
        if (p[P_IS]&(1u<<30)) return false;
        for (unsigned poll=0;poll<128;++poll) {
            if (p[P_CI]&1) continue;
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if ((p[P_IS]&(1u<<30))||(p[P_TFD]&1)) return false;
            if (sector&&!write) memcpy(sector,ahci_data,DISK_SECTOR);
            return true;
        }
        hardware_delay(1);
    }
    return false;
}
static bool ahci_transfer(unsigned index,uint64_t lba,void *sector,bool write) {
    uint8_t command=extended[index]?(write?0x35:0x25):(write?0xca:0xc8);
    if (lba>=cache[index].sectors) return false;
    uint64_t offset=lba-cache[index].start;
    if (!write&&dma_owner==index&&offset<cache[index].count) {
        memcpy(sector,ahci_data+offset*DISK_SECTOR,DISK_SECTOR);
        return true;
    }
    /* Reuse the port DMA buffer only until the next transfer. */
    unsigned count=1;
    if (!write&&dma_owner==index&&cache[index].count&&offset==cache[index].count) {
        uint64_t remaining=cache[index].sectors-lba;
        unsigned limit=ahci_read_limit(index);
        /* Metadata single-sector misses need only modest readahead. */
        if(limit>512)limit=512;
        count=remaining<limit?(unsigned)remaining:limit;
    }
    cache[index].count=0;
    if (!ahci_issue(index,command,lba,sector,write,count)) return false;
    if (!write) {
        cache[index].start=lba;
        cache[index].count=count;
    }
    return true;
}
static bool ahci_read_many(unsigned index,uint64_t lba,void *out,unsigned count){
    if(!count||count>ahci_read_limit(index)||lba>=cache[index].sectors||count>cache[index].sectors-lba)return false;
    uint64_t offset=lba-cache[index].start;
    if(dma_owner==index&&offset<cache[index].count&&count<=cache[index].count-offset){
        memcpy(out,ahci_data+offset*DISK_SECTOR,(size_t)count*DISK_SECTOR);return true;
    }
    unsigned fetch=count;
    if(dma_owner==index&&cache[index].count&&offset==cache[index].count){
        uint64_t remaining=cache[index].sectors-lba;
        unsigned limit=ahci_read_limit(index);
        /* Small sequential reads retain 256 KiB prefetch; large requests
         * may coalesce the full 4 MiB without speculative metadata I/O. */
        if(count<=512&&limit>512)limit=512;
        fetch=remaining<limit?(unsigned)remaining:limit;
    }
    cache[index].count=0;
    if(!ahci_issue(index,extended[index]?0x25:0xc8,lba,out,false,fetch))return false;
    if(fetch==READ_AHEAD_SECTORS&&!max_read_reported[index]){
        max_read_reported[index]=true;print("AHCI_MAX_BULK_READ_OK sectors=");number(fetch);print("\n");
    }
    cache[index].start=lba;cache[index].count=fetch;
    memcpy(out,ahci_data,(size_t)count*DISK_SECTOR);return true;
}
static bool ahci_flush(unsigned index) {
    return ahci_issue(index,extended[index]?0xea:0xe7,0,NULL,false,1);
}
bool ahci_probe(unsigned index,struct block_device *disk) {
    ahci_init();
    if (index>=PORT_COUNT||!(active_ports&(1u<<index))) return false;
    volatile uint32_t *p=port_regs(index);
    if ((p[P_SSTS]&0xf0f)!=0x103||(p[P_SIG]!=0x101&&p[P_SIG]!=UINT32_MAX)) return false;
    p[P_CMD]&=~1u;
    if (!wait_clear(p+P_CMD,1u<<15,500)) return false;
    p[P_CMD]&=~0x10u;
    if (!wait_clear(p+P_CMD,1u<<14,500)) return false;
    p[P_IE]=0;
    p[P_SERR]=UINT32_MAX;
    p[P_CLB]=(uint32_t)(uintptr_t)dma[index].headers;
    p[P_CLB+1]=0;
    p[P_FB]=(uint32_t)(uintptr_t)dma[index].fis;
    p[P_FB+1]=0;
    p[P_CMD]|=0x10;
    p[P_CMD]|=1;
    uint8_t id[DISK_SECTOR];
    cache[index].count=0;
    if (!ahci_issue(index,0xec,0,id,false,1)||!(le16(id+98)&0x300)) return false;
    if ((le16(id+212)&0xd000)==0x5000&&le32(id+234)!=256) return false;
    extended[index]=(le16(id+166)&0x4400)==0x4400;
    uint64_t sectors=extended[index]?disk_le64(id+200):le32(id+120);
    if (!sectors) return false;
    cache[index].sectors=sectors;
    *disk=(struct block_device){.sectors=sectors,.unit=index,.bus="SATA (AHCI)",
                               .transfer=ahci_transfer,.flush=ahci_flush,
                               .bulk_limit=ahci_read_limit(index),.read_many=ahci_read_many,.read_commands=ahci_commands};
    for (unsigned i=0;i<40;++i) disk->model[i]=(char)id[54+(i^1)];
    disk_trim_model(disk->model);
    return true;
}
