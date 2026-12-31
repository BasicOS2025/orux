/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"
#include "ahci-bulk.h"
#include "ahci-queue.h"

/* Read-ahead defaults to the measured faster 2 MiB setting; the build
 * may select the verified 4 MiB AHCI PRD limit. */
_Static_assert(ORUX_AHCI_BULK_SECTORS==4096||ORUX_AHCI_BULK_SECTORS==8192,"unsupported AHCI bulk size");
enum {
    PORT_COUNT=32, READ_AHEAD_SECTORS=ORUX_AHCI_BULK_SECTORS, LEGACY_READ_AHEAD_SECTORS=256, P_CLB=0, P_FB=2, P_IS=4, P_IE=5, P_CMD=6, P_TFD=8,
    P_SIG=9, P_SSTS=10, P_SERR=12, P_SACT=13, P_CI=14,
    AHCI_PORT_ERRORS=0x7d000000u
};
struct command_header {
    uint32_t flags, bytes, table, table_high, reserved[4];
};
struct command_table {
    uint8_t fis[64], atapi[16], reserved[48];
    struct ahci_prd prdt[AHCI_PRD_COUNT];
};
struct ahci_dma {
    struct command_header headers[32] __attribute__((aligned(1024)));
    uint8_t fis[256] __attribute__((aligned(256)));
    struct command_table tables[AHCI_QUEUE_SLOTS] __attribute__((aligned(128)));
};
_Static_assert(sizeof(struct command_header)==32,"AHCI command header layout");
_Static_assert(offsetof(struct command_table,prdt)==128,"AHCI PRDT offset");
_Static_assert(sizeof(struct command_table)%128==0,"AHCI table alignment");
static struct ahci_dma dma[PORT_COUNT];
/* The block API is synchronous. NCQ commands for one read-many call
 * can be active in parallel, with disjoint slices of this same 2/4 MiB
 * DMA arena. No per-port read-ahead allocation or caller DMA mapping. */
static uint8_t ahci_data[READ_AHEAD_SECTORS*DISK_SECTOR] __attribute__((aligned(4096)));
static unsigned dma_owner=UINT32_MAX;
static struct { uint64_t sectors,start; unsigned count; } cache[PORT_COUNT];
static volatile uint32_t *hba;
static uint32_t active_ports;
static bool scanned, extended[PORT_COUNT];
static unsigned ncq_depth[PORT_COUNT];
#ifdef __x86_64__
static struct ahci_read_policy read_policy[PORT_COUNT];
#endif
static bool ncq_reported[PORT_COUNT], prdt_reported[PORT_COUNT];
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
/* Static DMA objects live in the identity-mapped kernel. Keep the
 * existing 32-bit bus addresses, rejecting any unusable layout. */
static bool ahci_dma_range(const void *address,size_t bytes,unsigned alignment) {
    uint64_t base=(uintptr_t)address;
    return bytes&&!(base&(alignment-1u))&&base<=UINT32_MAX
        &&(uint64_t)bytes<=UINT64_C(0x100000000)-base;
}
static bool ahci_idle(volatile uint32_t *p) {
    return !p[P_CI]&&!p[P_SACT]&&wait_clear(p+P_TFD,0x88,500);
}
static bool ahci_claim_dma(unsigned index) {
    /* A failed command remains owner until the controller reports idle.
     * No live command can be overwritten on this or another port. */
    if (dma_owner<PORT_COUNT) {
        volatile uint32_t *previous=port_regs(dma_owner);
        if (previous[P_CI]||previous[P_SACT]) return false;
        cache[dma_owner].count=0;
    }
    dma_owner=index;
    return true;
}
static unsigned ahci_prepare(unsigned index,unsigned slot,uint8_t op,uint64_t lba,
                             unsigned count,unsigned offset,bool data,bool write,
                             bool queued) {
    struct command_table *table=&dma[index].tables[slot];
    if (!ahci_dma_range(table,sizeof(*table),128)) return 0;
    memset(table,0,sizeof(*table));
    if (!ahci_build_fis(table->fis,op,lba,count,extended[index],queued,slot)) return 0;
    unsigned entries=0;
    if (data) {
        if (!count||offset>READ_AHEAD_SECTORS||count>READ_AHEAD_SECTORS-offset) return 0;
        entries=ahci_build_prdt(table->prdt,(uintptr_t)(ahci_data+(size_t)offset*DISK_SECTOR),
                                count*DISK_SECTOR,queued?ahci_queue_segment(count):AHCI_SERIAL_PRD_BYTES);
        if (!entries) return 0;
    }
    dma[index].headers[slot]=(struct command_header){
        .flags=5u|(write?(1u<<6):0u)|(entries<<16),
        .table=(uint32_t)(uintptr_t)table};
    return entries+1u; /* zero denotes construction failure */
}
static bool ahci_wait_batch(volatile uint32_t *p,uint32_t mask,bool queued) {
    for (unsigned ms=0;ms<2000;++ms) {
        for (unsigned poll=0;poll<128;++poll) {
            if (p[P_IS]&AHCI_PORT_ERRORS) return false;
            if ((p[P_CI]&mask)||(queued&&(p[P_SACT]&mask))) continue;
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            return !(p[P_IS]&AHCI_PORT_ERRORS)&&!(p[P_TFD]&1);
        }
        hardware_delay(1);
    }
    return false;
}
static void ahci_report_prdt(unsigned index,unsigned entries) {
    if (entries>1&&!prdt_reported[index]) {
        prdt_reported[index]=true;
        print("AHCI_PRDT_MULTI_OK entries="); number(entries); print("\n");
    }
}
static bool ahci_issue(unsigned index,uint8_t op,uint64_t lba,void *sector,bool write,unsigned count) {
    if (!(active_ports&(1u<<index))) return false;
    volatile uint32_t *p=port_regs(index);
    if (!ahci_idle(p)||(!sector&&write)) return false;
    if (sector) {
        if (!count||count>ahci_read_limit(index)||!ahci_claim_dma(index)) return false;
        if (write) {
            if (count!=1) return false; /* writes remain serialized */
            memcpy(ahci_data,sector,DISK_SECTOR);
        }
    }
    unsigned prepared=ahci_prepare(index,0,op,lba,count,0,sector!=NULL,write,false);
    if (!prepared) return false;
    p[P_IS]=UINT32_MAX;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (op==0x25||op==0xc8) ++read_commands[index];
    p[P_CI]=1;
    if (!ahci_wait_batch(p,1,false)) return false;
    if (sector&&!write) memcpy(sector,ahci_data,DISK_SECTOR);
    ahci_report_prdt(index,prepared-1u);
    return true;
}
/* Only reads are issued concurrently. This does not change the ordering
 * of legacy writes or FLUSH. On failure abandon NCQ for this port.
 * The shared DMA arena and table/tag reuse are blocked while CI/SACT
 * still show outstanding commands; no unsafe reset or forced clearing. */
static bool ahci_try_ncq(unsigned index,uint64_t lba,unsigned count) {
    struct ahci_queue_request plan[AHCI_QUEUE_SLOTS];
    unsigned slots=ahci_plan_queue(count,ncq_depth[index],plan);
    if (!slots) return false;
    volatile uint32_t *p=port_regs(index);
    if (!ahci_idle(p)||!ahci_claim_dma(index)) return false;
    unsigned max_entries=0;
    for (unsigned slot=0;slot<slots;++slot) {
        unsigned prepared=ahci_prepare(index,slot,0x60,lba+plan[slot].offset,
                                       plan[slot].sectors,plan[slot].offset,true,false,true);
        if (!prepared) return false;
        if (prepared-1u>max_entries) max_entries=prepared-1u;
    }
    uint32_t mask=(1u<<slots)-1u;
    p[P_IS]=UINT32_MAX;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    /* AHCI PxSACT must be programmed before the PxCI doorbell. */
    p[P_SACT]=mask;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    read_commands[index]+=slots;
    p[P_CI]=mask;
    if (!ahci_wait_batch(p,mask,true)) {
        ncq_depth[index]=0;
        print("AHCI_NCQ_DISABLED_AFTER_ERROR port="); number(index); print("\n");
        return false;
    }
    ahci_report_prdt(index,max_entries);
    if (!ncq_reported[index]) {
        ncq_reported[index]=true;
        print("AHCI_NCQ_READ_OK slots="); number(slots); print(" sectors=");
        number(count); print(" max_prdt="); number(max_entries); print("\n");
    }
    return true;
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
    bool queued=false,trial=false,choice=false;
#ifdef ORUX_AHCI_FORCE_NCQ
    choice=ncq_depth[index]>1;
    (void)trial;
#elif defined(__x86_64__)
    /* Boot's contiguous image reads already use a large multi-entry
     * PRDT. Avoid multiplying controller commands on the measured
     * startup critical path; calibrate during normal operation. */
    if(!ui_lxqt_boot_loading()){
        trial=ncq_depth[index]>1&&!read_policy[index].mode&&fetch==READ_AHEAD_SECTORS;
        choice=ncq_depth[index]>1&&ahci_policy_choose(&read_policy[index],fetch==READ_AHEAD_SECTORS);
    }
#else
    (void)trial; /* Recovery keeps conservative serial reads. */
#endif
#ifdef __x86_64__
    uint64_t began=0,ended=0;
    bool timed=trial&&guest_monotonic_ms(&began);
#endif
    if(choice)queued=ahci_try_ncq(index,lba,fetch);
    if(!queued&&!ahci_issue(index,extended[index]?0x25:0xc8,lba,out,false,fetch))return false;
#ifdef __x86_64__
    if(trial){
        if(choice&&!queued)read_policy[index].mode=AHCI_POLICY_SERIAL;
        else{
            bool valid=timed&&guest_monotonic_ms(&ended)&&ended>=began;
            ahci_policy_record(&read_policy[index],queued,valid,valid?ended-began:0);
        }
        if(read_policy[index].mode){
            print("AHCI_CONTIGUOUS_POLICY port=");number(index);
            print(read_policy[index].mode==AHCI_POLICY_NCQ?" mode=NCQ":" mode=SERIAL");
            print(" serial_ms=");number(read_policy[index].elapsed[0]);
            print(" ncq_ms=");number(read_policy[index].elapsed[1]);print("\n");
        }
    }
#endif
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
    if (p[P_CI]||p[P_SACT]) return false;
    p[P_IE]=0;
    p[P_SERR]=UINT32_MAX;
    if (!ahci_dma_range(dma[index].headers,sizeof(dma[index].headers),1024)
        ||!ahci_dma_range(dma[index].fis,sizeof(dma[index].fis),256)
        ||!ahci_dma_range(ahci_data,sizeof(ahci_data),4096)) return false;
    memset(&dma[index],0,sizeof(dma[index]));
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
    unsigned supported=ahci_queue_depth(hba[0],le16(id+150),le16(id+152),extended[index]);
    enum ahci_media_kind media=ahci_media_kind(le16(id+434)); /* IDENTIFY word 217 */
    bool removable=(le16(id)&0x80u)!=0;
    ncq_depth[index]=0;
#ifdef __x86_64__
    read_policy[index]=(struct ahci_read_policy){0};
#endif
#ifndef ORUX_AHCI_NO_NCQ
    ncq_depth[index]=ahci_media_queue_depth(supported,media,removable);
#endif
    if (ncq_depth[index]>1) {
        print("AHCI_NCQ_CAPABLE port="); number(index);
        print(" depth="); number(ncq_depth[index]); print("\n");
    }
    print("AHCI_MEDIA_QUEUE_POLICY port=");number(index);
    print(media==AHCI_MEDIA_SOLID_STATE?" media=SSD":
        media==AHCI_MEDIA_ROTATING?" media=HDD":" media=UNKNOWN");
    print(" removable=");number(removable);
    print(" supported=");number(supported);
    print(" read_cap=");number(ncq_depth[index]>1?ncq_depth[index]:1);print("\n");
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
