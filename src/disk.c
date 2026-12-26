/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"
#include "exfat.h"
#include "guest_disk.h"
#include "sector_codec.h"
#include "disk-read-span.h"
#include "disk-raw-cache.h"
#include "ide-bm-prd.h"

enum { ATA=0x1f0, CTRL=0x3f6, SECTOR=DISK_SECTOR };
static struct block_device active_disk;
static bool probed, ambiguous;
static struct block_device targets[36]; /* IDE, 32 AHCI ports, NVMe, two UHCI ports */
static unsigned target_count;
static uint8_t selected_first[SECTOR],selected_last[SECTOR];

/* Always-on compressed sector cache.  LZSS-packed sectors use the small
 * compressed tier; incompressible reads use the separately bounded raw tier. */
enum { RAW_CACHE_BASE_SETS=256, RAW_CACHE_BOOT_SETS=2048 };
enum { COMPRESSED_CACHE_SLOTS=512, COMPRESSED_CACHE_BYTES=SECTOR_CODEC_BYTES,
       CACHE_WAYS=4 };
struct compressed_sector {
    uint64_t lba;
    uint32_t age;
    uint16_t length;
    bool valid;
    uint8_t data[COMPRESSED_CACHE_BYTES];
};
static struct compressed_sector compressed_cache[COMPRESSED_CACHE_SLOTS];
static struct sector_codec compressed_codec;
static struct {uint32_t raw_hits,packed_hits,backend_reads,packed_stores,raw_stores;} boot_disk_metrics;
static uint32_t compressed_clock;
static uint32_t bulk_reads,bulk_sectors,ide_commands;
/* Primary compatibility-mode ATA, one synchronous command. Keep DMA
 * memory kernel-owned, low/identity-mapped and aligned so two PRDs
 * represent the entire 256-sector ATA28 request without crossing 64 KiB. */
enum { IDE_BM_START=1, IDE_BM_READ=8, IDE_BM_ACTIVE=1, IDE_BM_ERROR=2,
       IDE_BM_IRQ=4, IDE_BM_DRIVE_BITS=0x60, IDE_BM_MAX_SECTORS=256 };
static struct ide_bm_prd ide_prdt[2] __attribute__((aligned(16)));
static uint8_t ide_bounce[IDE_BM_MAX_SECTORS*SECTOR] __attribute__((aligned(65536)));
static uint16_t ide_bm;
static bool ide_dma_enabled,ide_unusable,ide_dma_read_reported,ide_dma_write_reported;
/* Keep 4 MiB of raw data available at all times. A high-memory LXQt boot
   can borrow a larger cache temporarily; release it once both the real
   desktop and panel present. Writes invalidate whichever tier is active. */
static struct disk_raw_page raw_cache_base[RAW_CACHE_BASE_SETS][DISK_RAW_WAYS];
static struct disk_raw_page (*raw_cache)[DISK_RAW_WAYS]=raw_cache_base;
static unsigned raw_cache_sets=RAW_CACHE_BASE_SETS;
static size_t raw_cache_reserved;
static size_t raw_cache_bytes(unsigned sets){return sizeof(*raw_cache)*sets;}
void disk_cache_boot_prepare(void){
#ifdef __x86_64__
    if(raw_cache_reserved||available_mib()<1024)return;
    size_t bytes=(raw_cache_bytes(RAW_CACHE_BOOT_SETS)+4095u)&~(size_t)4095u;
    struct disk_raw_page (*next)[DISK_RAW_WAYS]=disk_cache_memory_allocate(bytes);
    if(!next)return;
    memset(next,0,bytes);
    disk_raw_rehash(next,RAW_CACHE_BOOT_SETS,raw_cache,raw_cache_sets,compressed_clock);
    raw_cache=next;raw_cache_sets=RAW_CACHE_BOOT_SETS;raw_cache_reserved=bytes;
    /* The base tier isn't live while the borrowed tier owns the cache. */
    memset(raw_cache_base,0,sizeof(raw_cache_base));
#endif
}
void disk_cache_boot_finish(void){
    if(!raw_cache_reserved)return;
    memset(raw_cache_base,0,sizeof(raw_cache_base));
    disk_raw_rehash(raw_cache_base,RAW_CACHE_BASE_SETS,raw_cache,raw_cache_sets,compressed_clock);
    void *old=raw_cache;size_t bytes=raw_cache_reserved;
    raw_cache=raw_cache_base;raw_cache_sets=RAW_CACHE_BASE_SETS;raw_cache_reserved=0;
    disk_cache_memory_release(old,bytes);
    print("BASICOS_DISK_CACHE_RELEASE KiB ");number((uint32_t)(bytes>>10));print("\n");
}
static unsigned sector_set(uint64_t lba,unsigned sets){return (unsigned)(lba^(lba>>11)^(lba>>22)^(lba>>33))&(sets-1);}
static bool raw_cache_read(uint64_t lba,uint8_t *out){
    return disk_raw_read(raw_cache,raw_cache_sets,&compressed_clock,lba,out,1)==1;
}
static void raw_cache_store(uint64_t lba,const uint8_t *data){
    disk_raw_store(raw_cache,raw_cache_sets,&compressed_clock,lba,data,1);
}

static void compressed_cache_clear(void) {
    memset(compressed_cache,0,sizeof(compressed_cache));
    memset(raw_cache,0,raw_cache_bytes(raw_cache_sets));compressed_clock=0;
    memset(&compressed_codec,0,sizeof(compressed_codec));memset(&boot_disk_metrics,0,sizeof(boot_disk_metrics));bulk_reads=bulk_sectors=0;
}
static void compressed_cache_invalidate(uint64_t lba) {
    unsigned first=sector_set(lba,COMPRESSED_CACHE_SLOTS/CACHE_WAYS)*CACHE_WAYS;
    for(unsigned i=first;i<first+CACHE_WAYS;i++)if(compressed_cache[i].valid&&compressed_cache[i].lba==lba)compressed_cache[i].valid=false;
    disk_raw_invalidate(raw_cache,raw_cache_sets,lba);
}
void disk_cache_info(unsigned *sectors,unsigned *encoded_bytes) {
    unsigned count=0,encoded=0;
    for (unsigned i=0;i<COMPRESSED_CACHE_SLOTS;++i) if (compressed_cache[i].valid) {
        ++count;
        encoded+=compressed_cache[i].length;
    }
    if (sectors) *sectors=count;
    if (encoded_bytes) *encoded_bytes=encoded;
}
void disk_boot_metrics(const char *phase){
    print("BASICOS_DISK_METRICS ");print(phase);
#ifdef __x86_64__
    uint64_t ms;if(guest_monotonic_ms(&ms)){print(" monotonic_ms=");number((uint32_t)ms);}
#endif
    print(" raw_capacity_kib=");number((uint32_t)(raw_cache_bytes(raw_cache_sets)>>10));
    print(" raw_hits=");number(boot_disk_metrics.raw_hits);
    print(" packed_hits=");number(boot_disk_metrics.packed_hits);
    /* Requests to disk backend, not actual controller commands (AHCI read-ahead). */
    print(" backend_reads=");number(boot_disk_metrics.backend_reads);
    print(" packed_stores=");number(boot_disk_metrics.packed_stores);
    print(" raw_stores=");number(boot_disk_metrics.raw_stores);
    print(" bulk_reads=");number(bulk_reads);print(" bulk_sectors=");number(bulk_sectors);
    if(active_disk.read_commands){print(" controller_read_commands=");number(active_disk.read_commands(active_disk.unit));}
    print("\n");
}
static void ata_delay(void) {
    for (unsigned i=0;i<4;++i) (void)inb(CTRL);
}
static bool ata_wait(bool data) {
    for (unsigned i=0;i<2000000;++i) {
        uint8_t status=inb(ATA+7);
        if (!status||status==0xff) return false;
        if (status&0x80) continue;
        if (status&0x21) return false;
        if (!data||(status&8)) return true;
    }
    return false;
}
/* Match PCI mass-storage/IDE with bus-master capability and primary
 * compatibility mode. Primary legacy I/O must already be decoded.
 * Native-mode controllers with different taskfile ports are not this
 * driver, and an absent/invalid BMIDE BAR leaves PIO unchanged. */
static void ata_dma_probe(const uint16_t words[256]){
    if(!ide_bm_selected(words))return;
    uint32_t pci=pci_find_class(0x010180u,0xffff81u);
    if(pci==UINT32_MAX)return;
    uint32_t command=pci_read(pci,4),bar=pci_read(pci,0x20),base=bar&~15u;
    if(!(command&1u)||(bar&15u)!=1u||!base||base>0xfff0u)return;
    if(!ide_bm_table_valid((uintptr_t)ide_prdt,2)||
       ide_bm_prds(ide_prdt,2,(uintptr_t)ide_bounce,sizeof(ide_bounce))!=2)return;
    uint16_t bm=(uint16_t)base;
    /* Never take over a running command or start a disk with no current
     * DMA mode. Enable only PCI bus mastering, not another I/O decoder. */
    if((inb(bm)&IDE_BM_START)||(inb(bm+2)&IDE_BM_ACTIVE))return;
    pci_write(pci,4,(command&0xffffu)|4u);
    if((pci_read(pci,4)&5u)!=5u)return;
    ide_bm=bm;
    ide_dma_enabled=true;
    print("IDE_BUS_MASTER_DMA_READY\n");
}
static bool ata_identify(struct block_device *disk) {
    outb(CTRL,2);
    outb(ATA+6,0xa0);
    ata_delay();
    for (unsigned i=2;i<=5;++i) outb(ATA+i,0);
    outb(ATA+7,0xec);
    ata_delay();
    if (!ata_wait(true)||inb(ATA+4)||inb(ATA+5)) return false;
    uint16_t words[256];
    for (unsigned i=0;i<256;++i) words[i]=inw(ATA);
    if (!(words[49]&0x200)) return false;
    if ((words[106]&0xd000)==0x5000 && (words[117]!=256||words[118])) return false;
    disk->sectors=(uint32_t)words[61]<<16|words[60];
    if (disk->sectors>0x10000000u) disk->sectors=0x10000000u;
    for (unsigned i=0;i<20;++i) {
        disk->model[i*2]=(char)(words[27+i]>>8);
        disk->model[i*2+1]=(char)words[27+i];
    }
    disk_trim_model(disk->model);
    if(disk->sectors)ata_dma_probe(words);
    return disk->sectors!=0;
}
static bool ata_prepare(uint32_t lba,unsigned count) {
    if (ide_unusable||!count||count>IDE_BM_MAX_SECTORS||
        lba>=0x10000000u||count>0x10000000u-lba) return false;
    outb(ATA+6,0xe0|(uint8_t)(lba>>24));
    ata_delay();
    if (!ata_wait(false)||(inb(CTRL)&8)) return false;
    outb(ATA+2,(uint8_t)count);
    outb(ATA+3,(uint8_t)lba);
    outb(ATA+4,(uint8_t)(lba>>8));
    outb(ATA+5,(uint8_t)(lba>>16));
    return true;
}
static bool ata_start(uint32_t lba,uint8_t operation,unsigned count) {
    if(!ata_prepare(lba,count))return false;
    outb(ATA+7,operation);
    ata_delay();
    return ata_wait(true);
}
static void ata_dma_clear_status(void){
    uint8_t status=inb(ide_bm+2);
    outb(ide_bm+2,(status&IDE_BM_DRIVE_BITS)|IDE_BM_ERROR|IDE_BM_IRQ);
}
static bool ata_dma_stop(uint8_t direction){
    outb(ide_bm,direction);
    for(unsigned i=0;i<20;++i){
        if(!(inb(ide_bm+2)&IDE_BM_ACTIVE))return true;
        hardware_delay(1);
    }
    return !(inb(ide_bm+2)&IDE_BM_ACTIVE);
}
/* Failed DMA must stop touching the reserved buffer before any PIO.
 * Reset the taskfile because a partial/aborted command can retain DRQ
 * or BSY. Quarantine the device if neither stop nor reset succeeds. */
static void ata_dma_failed(uint8_t direction){
    ide_dma_enabled=false;
    if(!ata_dma_stop(direction)){ide_unusable=true;return;}
    ata_dma_clear_status();
    (void)inb(ATA+7);
    outb(CTRL,6);hardware_delay(1);
    outb(CTRL,2);hardware_delay(2);
    outb(ATA+6,0xa0);ata_delay();
    if(!ata_wait(false)||(inb(CTRL)&8))ide_unusable=true;
    print(ide_unusable?"IDE_DMA_UNSAFE_STOP\n":"IDE_DMA_RESET_PIO_FALLBACK\n");
}
static bool ata_dma_transfer(uint32_t lba,void *sector,unsigned count,bool write){
    size_t bytes=(size_t)count*SECTOR;
    uint8_t direction=write?0:IDE_BM_READ;
    if(!ide_dma_enabled||ide_unusable||!count||count>IDE_BM_MAX_SECTORS||
       !ide_bm_prds(ide_prdt,2,(uintptr_t)ide_bounce,bytes))return false;
    if(!ata_dma_stop(direction)){ata_dma_failed(direction);return false;}
    ata_dma_clear_status();
    if(!ata_prepare(lba,count)){
        ata_dma_failed(direction);return false;
    }
    if(write)memcpy(ide_bounce,sector,bytes);
    outl(ide_bm+4,(uint32_t)(uintptr_t)ide_prdt);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if(!write)++ide_commands;
    outb(ATA+7,write?0xca:0xc8);
    outb(ide_bm,direction|IDE_BM_START);
    /* The bus master moves every word; poll only completion/status.
     * Alternate ATA status avoids clearing IRQ while a command runs. */
    bool completed=false;
    uint8_t last_bm=0,last_ata=0;
    /* START takes effect before its port write returns. A short transfer
     * can complete before the first poll; nIEN can suppress IRQ, so a
     * sampled ACTIVE transition or IRQ is not required for polling. */
    for(unsigned ms=0;ms<2000&&!completed;++ms){
        for(unsigned poll=0;poll<128;++poll){
            uint8_t bm=inb(ide_bm+2),ata=inb(CTRL);
            last_bm=bm;last_ata=ata;
            if((bm&IDE_BM_ERROR)||!ata||ata==0xff||
               (!(ata&0x80)&&(ata&0x21)))goto fail;
            if(!(bm&IDE_BM_ACTIVE)&&!(ata&0x88)){
                completed=true;break;
            }
            relax();
        }
        if(!completed)hardware_delay(1);
    }
    if(!completed||!ata_dma_stop(direction))goto fail;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    uint8_t bm=inb(ide_bm+2),ata=inb(ATA+7);
    last_bm=bm;last_ata=ata;
    if((bm&(IDE_BM_ACTIVE|IDE_BM_ERROR))||!ata||ata==0xff||
       (ata&0xa9))goto fail;
    ata_dma_clear_status();
    if(!write){
        memcpy(sector,ide_bounce,bytes);
        if(!ide_dma_read_reported||count==IDE_BM_MAX_SECTORS){
            if(!ide_dma_read_reported){ide_dma_read_reported=true;print("IDE_BUS_MASTER_DMA_READ_OK\n");}
            /* Report maximum-size completion once, not each I/O. */
            static bool max_reported;
            if(count==IDE_BM_MAX_SECTORS&&!max_reported){
                max_reported=true;print("IDE_BUS_MASTER_DMA_MAX_READ_OK sectors=256\n");
            }
        }
    }else if(!ide_dma_write_reported){ide_dma_write_reported=true;print("IDE_BUS_MASTER_DMA_WRITE_OK\n");}
    return true;
fail:
    print("IDE_DMA_TRANSFER_ERROR lba=");number(lba);print(" count=");number(count);
    print(" write=");number(write);print(" bm_status=");number(last_bm);
    print(" ata_status=");number(last_ata);print("\n");
    ata_dma_failed(direction);return false;
}
static bool ata_read_pio(uint64_t lba,void *destination,unsigned count) {
    if(!count||count>IDE_BM_MAX_SECTORS||lba>=0x10000000u||
       count>0x10000000u-lba||ide_unusable)return false;
    /* The ATA 28-bit sector-count register encodes 256 as zero. */
    if (!ata_start((uint32_t)lba,0x20,count)) return false;
    ++ide_commands;
    uint8_t *out=destination;
    for(unsigned s=0;s<count;++s){
        if(s&&!ata_wait(true))return false;
        for (unsigned i=0;i<SECTOR;i+=2) {
            uint16_t word=inw(ATA);
            out[i]=(uint8_t)word;out[i+1]=(uint8_t)(word>>8);
        }
        out+=SECTOR;ata_delay();
    }
    return ata_wait(false);
}
static bool ata_read_many(unsigned unit,uint64_t lba,void *destination,unsigned count){
    (void)unit;
    if(!count||count>IDE_BM_MAX_SECTORS||lba>=0x10000000u||
       count>0x10000000u-lba||ide_unusable)return false;
    if(ide_dma_enabled&&ata_dma_transfer((uint32_t)lba,destination,count,false))return true;
    /* Read retry may use PIO only after a verified safe reset. */
    if(ide_unusable)return false;
    return ata_read_pio(lba,destination,count);
}
static bool ata_read(uint32_t lba,uint8_t *out){return ata_read_many(0,lba,out,1);}
static uint32_t ata_commands(unsigned unit){(void)unit;return ide_commands;}
static bool ata_write(uint32_t lba,const uint8_t *bytes) {
    /* Do not retry a potentially partial DMA write automatically. */
    if(ide_unusable)return false;
    if(ide_dma_enabled)return ata_dma_transfer(lba,(void *)bytes,1,true);
    if (!ata_start(lba,0x30,1)) return false;
    for (unsigned i=0;i<SECTOR;i+=2) outw(ATA,le16(bytes+i));
    ata_delay();
    return ata_wait(false);
}
static bool ata_flush(unsigned unit) {
    (void)unit;
    if(ide_unusable)return false;
    outb(ATA+7,0xe7);
    ata_delay();
    return ata_wait(false);
}

static bool ata_transfer(unsigned unit,uint64_t lba,void *sector,bool write) {
    (void)unit;
    if (lba>=0x10000000u) return false;
    return write?ata_write((uint32_t)lba,sector):ata_read((uint32_t)lba,sector);
}
static bool ata_probe(struct block_device *disk) {
    *disk=(struct block_device){.bus="IDE",.transfer=ata_transfer,.flush=ata_flush,.bulk_limit=256,.read_many=ata_read_many,.read_commands=ata_commands};
    return ata_identify(disk);
}
static bool installed_sector(const uint8_t *sector) {
    return !memcmp(sector+440,"ORUX",4)&&le16(sector+510)==0xaa55&&le32(sector+454)==2048;
}
static bool empty_candidate(const struct block_device *disk,const uint8_t *first) {
    uint8_t last[SECTOR];
    for (unsigned i=0;i<SECTOR;++i) if (first[i]) return false;
    if (!disk->transfer(disk->unit,disk->sectors-1,last,false)) return false;
    for (unsigned i=0;i<SECTOR;++i) if (last[i]) return false;
    return true;
}
static void consider_disk(const struct block_device *disk) {
    uint8_t first[SECTOR];
    if (!disk->sectors||!disk->transfer(disk->unit,0,first,false)) return;
    if (target_count<sizeof(targets)/sizeof(targets[0])) targets[target_count++]=*disk;
    if (in_installer()) return;
    if (!installed_sector(first)) return;
    if (active_disk.sectors) ambiguous=true;
    else active_disk=*disk;
}
static bool disk_probe(void) {
    if (probed) return active_disk.sectors&&!ambiguous;
    probed=true;
    struct block_device disk;
    if (ata_probe(&disk)) consider_disk(&disk);
    for (unsigned port=0;port<32;++port) if (ahci_probe(port,&disk)) consider_disk(&disk);
    if (nvme_probe(&disk)) consider_disk(&disk);
    for (unsigned i=0;i<2;i++) if (usb_disk_probe(i,&disk)) consider_disk(&disk);
    return active_disk.sectors&&!ambiguous;
}
static bool cached_packed_sector(uint64_t lba,uint8_t *out) {
    unsigned first=sector_set(lba,COMPRESSED_CACHE_SLOTS/CACHE_WAYS)*CACHE_WAYS;
    for (unsigned i=first;i<first+CACHE_WAYS;++i) {
        struct compressed_sector *entry=&compressed_cache[i];
        if (entry->valid&&entry->lba==lba) {
            if (sector_codec_unpack(entry->data,entry->length,out)) {
                entry->age=++compressed_clock;++boot_disk_metrics.packed_hits;
                return true;
            }
            entry->valid=false;
        }
    }
    return false;
}
static bool cached_sector(uint64_t lba,uint8_t *out) {
    if(raw_cache_read(lba,out)){++boot_disk_metrics.raw_hits;return true;}
    return cached_packed_sector(lba,out);
}
static void cache_sector(uint64_t lba,const uint8_t *out){
    unsigned first=sector_set(lba,COMPRESSED_CACHE_SLOTS/CACHE_WAYS)*CACHE_WAYS;
    uint8_t packed[COMPRESSED_CACHE_BYTES];
    /* A cheap sampling heuristic skips costly compression attempts for
     * high-entropy sectors. This affects only cache placement, never bytes. */
    bool likely_compressible=false;
    for(unsigned i=0;i<SECTOR;i+=32){
        if(le32(out+i)==le32(out+i+4)){likely_compressible=true;break;}
    }
    size_t length=likely_compressible?sector_codec_pack(&compressed_codec,out,packed):0;
    if (!length){++boot_disk_metrics.raw_stores;raw_cache_store(lba,out);return;}
    unsigned slot=first;
    uint32_t oldest=0;
    for (unsigned i=first;i<first+CACHE_WAYS;++i) {
        struct compressed_sector *entry=&compressed_cache[i];
        if (!entry->valid) { slot=i; break; }
        uint32_t age=compressed_clock-entry->age;
        if (age>=oldest) { oldest=age; slot=i; }
    }
    struct compressed_sector *entry=&compressed_cache[slot];
    entry->lba=lba;
    entry->length=(uint16_t)length;
    memcpy(entry->data,packed,length);
    entry->age=++compressed_clock;
    entry->valid=true;++boot_disk_metrics.packed_stores;
}

/* One raw lookup per aligned folio; packed cache still uses per-sector
   metadata for the missing raw bits. Preserve exact membership semantics. */
static uint8_t cache_mask(uint64_t lba){
    struct disk_raw_page *page=disk_raw_find(raw_cache,raw_cache_sets,lba/DISK_RAW_PAGE_SECTORS);
    uint8_t mask=page?page->valid:0;
    for(unsigned i=0;i<DISK_RAW_PAGE_SECTORS;i++)if(!(mask&(1u<<i))){
        uint64_t sector=lba+i;
        unsigned first=sector_set(sector,COMPRESSED_CACHE_SLOTS/CACHE_WAYS)*CACHE_WAYS;
        for(unsigned j=first;j<first+CACHE_WAYS;j++)if(compressed_cache[j].valid&&compressed_cache[j].lba==sector){
            mask|=(uint8_t)(1u<<i);break;
        }
    }
    return mask;
}
/* Overlay the cached islands of a merged read by folio, not by
   redoing the same raw lookup and copying through a 512-byte buffer
   for every sector. Preserve raw precedence and never overwrite fresh
   controller bytes on a failed packed decode. */
static void overlay_cached_range(uint64_t lba,uint8_t *out,unsigned count,uint8_t *cached){
    for(unsigned i=0;i<count;){
        uint64_t sector=lba+i;
        unsigned at=(unsigned)(sector&7u),n=8u-at;
        if(n>count-i)n=count-i;
        struct disk_raw_page *page=disk_raw_find(raw_cache,raw_cache_sets,sector/8u);
        unsigned bits=page?((page->valid>>at)&((1u<<n)-1u)):0;
        if(bits)page->age=++compressed_clock;
        for(unsigned j=0;j<n;){
            if(bits&(1u<<j)){
                unsigned run=1;
                while(j+run<n&&(bits&(1u<<(j+run))))++run;
                memcpy(out+(size_t)(i+j)*SECTOR,page->data+(size_t)(at+j)*SECTOR,(size_t)run*SECTOR);
                boot_disk_metrics.raw_hits+=run;
                for(unsigned k=0;k<run;k++)cached[(i+j+k)>>3]|=(uint8_t)(1u<<((i+j+k)&7));
                j+=run;
            }else{
                uint8_t bytes[SECTOR];
                if(cached_packed_sector(sector+j,bytes)){
                    memcpy(out+(size_t)(i+j)*SECTOR,bytes,SECTOR);
                    cached[(i+j)>>3]|=(uint8_t)(1u<<((i+j)&7));
                }
                ++j;
            }
        }
        i+=n;
    }
}
static bool read_sector(uint64_t lba,uint8_t *out){
    if(lba>=active_disk.sectors)return false;
    if(cached_sector(lba,out))return true;
    if(!active_disk.transfer(active_disk.unit,lba,out,false))return false;
    ++boot_disk_metrics.backend_reads;cache_sector(lba,out);return true;
}
/* Merge short cached islands into a single controller operation. Cached bytes
 * still take precedence: overlay them before inserting any misses, so an
 * insertion cannot evict a later cached sector. A failed merged read retries
 * the original contiguous miss run, preserving prior error semantics. */
static bool read_sectors(uint64_t lba,uint8_t *out,unsigned count){
    if(!count)return true;
    if(lba>=active_disk.sectors||count>active_disk.sectors-lba)return false;
    while(count){
        unsigned hits=disk_raw_read(raw_cache,raw_cache_sets,&compressed_clock,lba,out,count);
        if(hits){boot_disk_metrics.raw_hits+=hits;lba+=hits;out+=(size_t)hits*SECTOR;count-=hits;continue;}
        if(cached_sector(lba,out)){++lba;out+=SECTOR;--count;continue;}
        unsigned n=1,first=1,limit=active_disk.bulk_limit;
        if(limit>count)limit=count;
        if(limit>DISK_READ_SPAN_MAX)limit=DISK_READ_SPAN_MAX;
        if(active_disk.read_many&&limit>1)
            n=disk_read_span_mask(lba,limit,cache_mask,&first);
        if(n>1&&!active_disk.read_many(active_disk.unit,lba,out,n)){
            if(n==first)return false;
            n=first;
            if(n>1&&!active_disk.read_many(active_disk.unit,lba,out,n))return false;
        }
        if(n>1){
            ++bulk_reads;bulk_sectors+=n;
            boot_disk_metrics.backend_reads+=n;
            if(n>first){
                uint8_t cached[(DISK_READ_SPAN_MAX+7)/8]={0};
                overlay_cached_range(lba,out,n,cached);
                /* Large file reads already provide contiguous bytes. Cache
                   them in page-sized runs, avoiding per-sector compression
                   and metadata overhead in the streaming path. Overlay all
                   prior cache hits before replacing any cache page. */
                if(n>=128){
                    disk_raw_store(raw_cache,raw_cache_sets,&compressed_clock,lba,out,n);
                    boot_disk_metrics.raw_stores+=n;
                }else for(unsigned i=0;i<n;++i)
                    if(!(cached[i>>3]&(1u<<(i&7))))
                        cache_sector(lba+i,out+(size_t)i*SECTOR);
            }else if(n>=128){
                disk_raw_store(raw_cache,raw_cache_sets,&compressed_clock,lba,out,n);
                boot_disk_metrics.raw_stores+=n;
            }else for(unsigned i=0;i<n;++i)
                cache_sector(lba+i,out+(size_t)i*SECTOR);
        }else{
            if(!active_disk.transfer(active_disk.unit,lba,out,false))return false;
            ++boot_disk_metrics.backend_reads;cache_sector(lba,out);
        }
        lba+=n;out+=(size_t)n*SECTOR;count-=n;
    }
    return true;
}
static bool write_sector(uint64_t lba,const uint8_t *bytes) {
    if (lba>=active_disk.sectors) return false;
    compressed_cache_invalidate(lba);
    return active_disk.transfer(active_disk.unit,lba,(void *)bytes,true);
}
static bool flush_disk(void) { return active_disk.flush(active_disk.unit); }

unsigned disk_target_count(void) { (void)disk_probe(); return target_count; }
const struct block_device *disk_device(unsigned index) {
    return index<disk_target_count()?&targets[index]:NULL;
}
bool disk_select(unsigned index) {
    if (!in_installer()||index>=disk_target_count()) return false;
    active_disk=targets[index];
    compressed_cache_clear();
    if (read_sector(0,selected_first)&&read_sector(active_disk.sectors-1,selected_last)) return true;
    active_disk.sectors=0;
    return false;
}
const char *disk_model(void) { return disk_probe()?active_disk.model:NULL; }
const char *disk_bus(void) { return disk_probe()?active_disk.bus:NULL; }
bool disk_ambiguous(void) { (void)disk_probe(); return ambiguous; }
uint32_t disk_mib(void) {
    if (!disk_probe()) return 0;
    uint64_t mib=active_disk.sectors>>11;
    return mib>UINT32_MAX?UINT32_MAX:(uint32_t)mib;
}
bool disk_empty(void) {
    uint8_t first[SECTOR];
    return disk_probe()&&read_sector(0,first)&&empty_candidate(&active_disk,first);
}
enum { CONFIG_LBA=2047 };
_Static_assert(sizeof(struct system_config)<=SECTOR-13,"BasicOS configuration fits one sector");
static uint32_t config_digest(const uint8_t *data,size_t n) {
    uint32_t hash=2166136261u;
    for (size_t i=0;i<n;++i) hash=(hash^data[i])*16777619u;
    return hash;
}
static void encode_config(uint8_t sector[SECTOR],const struct system_config *config) {
    memset(sector,0,SECTOR);
    memcpy(sector,"BASICCFG",8); sector[8]=3;
    memcpy(sector+13,config,sizeof(*config));
    uint32_t hash=config_digest(sector+13,sizeof(*config));
    for (unsigned i=0;i<4;++i) sector[9+i]=(uint8_t)(hash>>(8*i));
}
static bool config_disk(void) {
    uint8_t sector[SECTOR];
    return disk_probe()&&read_sector(0,sector)&&installed_sector(sector);
}
bool config_load(void) {
    uint8_t sector[SECTOR];
    if (!config_disk()||!read_sector(CONFIG_LBA,sector)||memcmp(sector,"BASICCFG",8)) return false;
    size_t size=sector[8]==1?offsetof(struct system_config,preferences):
        sector[8]==2?offsetof(struct system_config,utc_quarters):
        sector[8]==3?sizeof(struct system_config):0;
    if (!size||le32(sector+9)!=config_digest(sector+13,size)) return false;
    struct system_config copy={0};
    memcpy(&copy,sector+13,size);
    unsigned options=CONFIG_OFFLINE|CONFIG_LOGIN|CONFIG_SUDO;
    if (sector[8]>=2) options|=CONFIG_UI;
    if (copy.user[sizeof(copy.user)-1]||(copy.flags&~options)) return false;
    *system_config()=copy;
    return true;
}
bool config_store(const struct system_config *config) {
    uint8_t sector[SECTOR], saved[SECTOR];
    if (!config_disk()||!read_sector(CONFIG_LBA,saved)) return false;
    uint8_t set=0;
    for (unsigned i=0;i<SECTOR;++i) set|=saved[i];
    if (set&&memcmp(saved,"BASICCFG",8)) return false;
    encode_config(sector,config);
    if (!write_sector(CONFIG_LBA,sector)||!flush_disk()||!read_sector(CONFIG_LBA,saved)||
        memcmp(sector,saved,SECTOR)) return false;
    *system_config()=*config;
    return true;
}
bool disk_install(bool format,const struct file *image,const char *lang_code,const char *key_code,void (*progress)(unsigned)) {
    if (!image||image->size<2*SECTOR||memcmp(image->data,"ORUXINST",8)||
        !in_installer()||!disk_probe()||active_disk.sectors<2097152||(!format&&!disk_empty())) return false;
    uint8_t check[SECTOR];
    if (!read_sector(0,check)||memcmp(check,selected_first,SECTOR)||
        !read_sector(active_disk.sectors-1,check)||memcmp(check,selected_last,SECTOR)) return false;
    uint32_t sectors=le32(image->data+8), language=le32(image->data+12), keyboard=le32(image->data+16);
    uint32_t required=le32(image->data+20);
    if (required<sectors||required>active_disk.sectors||!sectors||(image->size-SECTOR)%SECTOR||
        sectors!=(image->size-SECTOR)/SECTOR||language/SECTOR>=sectors||language%SECTOR==511||
        language<SECTOR||language>=image->size-SECTOR-1||keyboard<SECTOR||
        keyboard>=image->size-SECTOR-1||keyboard%SECTOR==511) return false;
    const uint8_t *disk=image->data+SECTOR;
    if (sectors<=CONFIG_LBA||memcmp(disk+CONFIG_LBA*SECTOR,"BASICCFG",8)||memcmp(disk+language,"tr",2)||memcmp(disk+keyboard,"us",2)||memcmp(disk+440,"ORUX",4)) return false;
    uint8_t patched[SECTOR];
    unsigned last=0;
    if (format) {
        memset(check,0,sizeof(check));
        if (!write_sector(0,check)) return false;
        /* Clear the backup GPT as well as the primary table replaced by the image. */
        for (unsigned i=1;i<=33;i++)
            if (!write_sector(active_disk.sectors-i,check)) return false;
        if (!flush_disk()) return false;
    }
    /* Leave sector zero blank until the boot files are durable. */
    for (uint32_t lba=1;lba<sectors;++lba) {
        const uint8_t *src=disk+(size_t)lba*SECTOR;
        bool language_sector=lba==language/SECTOR;
        bool keyboard_sector=lba==keyboard/SECTOR;
        if (language_sector||keyboard_sector) {
            memcpy(patched,src,SECTOR);
            if (language_sector) memcpy(patched+language%SECTOR,lang_code,2);
            if (keyboard_sector) memcpy(patched+keyboard%SECTOR,key_code,2);
            src=patched;
        }
        if (lba==CONFIG_LBA) { encode_config(patched,system_config()); src=patched; }
        if (!write_sector(lba,src)) return false;
        unsigned percent=lba*100/sectors;
        if (percent>=last+5) { progress(percent); last=percent; }
    }
    if (!flush_disk()||!write_sector(0,disk)||!flush_disk()) return false;
    progress(100);
    return true;
}

struct fat16 {
    uint32_t fat, root, data, last_cluster;
    unsigned per_cluster, roots, fat_size, copies;
};
static bool fat16_open(struct fat16 *fs) {
    uint8_t sector[SECTOR];
    if (!disk_probe()||!read_sector(0,sector)||!installed_sector(sector)) return false;
    uint32_t start=le32(sector+454), length=le32(sector+458);
    if (!start||start>=active_disk.sectors||length>active_disk.sectors-start||!read_sector(start,sector)) return false;
    unsigned per_cluster=sector[13], reserved=le16(sector+14), copies=sector[16];
    unsigned roots=le16(sector+17), fat_sectors=le16(sector+22);
    uint32_t total=le16(sector+19);
    if (!total) total=le32(sector+32);
    uint32_t before_data=reserved+copies*fat_sectors+(roots+15)/16;
    if (le16(sector+11)!=SECTOR||!per_cluster||per_cluster>64||
        (per_cluster&(per_cluster-1))||!reserved||!copies||copies>2||!roots||!fat_sectors||
        total>length||before_data>=total) return false;
    uint32_t clusters=(total-before_data)/per_cluster;
    if (clusters<4085||clusters>=65525||clusters+2>(uint32_t)fat_sectors*256) return false;
    *fs=(struct fat16){start+reserved,start+reserved+copies*fat_sectors,
                       start+before_data,clusters+1,per_cluster,roots,fat_sectors,copies};
    return true;
}
static uint32_t cluster_lba(const struct fat16 *fs,unsigned cluster) {
    return fs->data+(cluster-2)*fs->per_cluster;
}
static unsigned next_cluster(const struct fat16 *fs,unsigned cluster) {
    uint8_t sector[SECTOR];
    if (!read_sector(fs->fat+cluster/256,sector)) return 0xfff7;
    return le16(sector+2*(cluster%256));
}
static bool valid_cluster(const struct fat16 *fs,unsigned cluster) {
    return cluster>=2&&cluster<=fs->last_cluster;
}
static unsigned apps_dir(const struct fat16 *fs) {
    uint8_t sector[SECTOR];
    for (unsigned i=0;i<fs->roots;++i) {
        if (!(i%16)&&!read_sector(fs->root+i/16,sector)) return 0;
        const uint8_t *entry=sector+(i%16)*32;
        if (!entry[0]) return 0;
        if ((entry[11]&0x10)&&!memcmp(entry,"APPS       ",11)) return le16(entry+26);
    }
    return 0;
}
static char lower(uint8_t c) { return (char)(c>='A'&&c<='Z'?c+32:c); }
static void short_name(const uint8_t *entry,char *out) {
    for (unsigned i=0;i<8&&entry[i]!=' ';++i) *out++=lower(entry[i]);
    if (entry[8]!=' ') {
        *out++='.';
        for (unsigned i=8;i<11&&entry[i]!=' ';++i) *out++=lower(entry[i]);
    }
    *out=0;
}
struct long_name { char text[196]; uint16_t codes[65]; unsigned next; uint8_t sum; bool enabled; };
static void name_part(struct long_name *name,const uint8_t *entry) {
    static const uint8_t positions[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned part=entry[0]&31;
    if (entry[0]&64) {
        memset(name->codes,0,sizeof(name->codes));
        name->next=part;
        name->sum=entry[13];
        name->enabled=part>=1&&part<=5;
    }
    if (!name->enabled||!part||part!=name->next||entry[13]!=name->sum) {
        name->enabled=false;
        return;
    }
    --name->next;
    for (unsigned i=0;i<13;++i) {
        unsigned c=le16(entry+positions[i]);
        if (!c||c==0xffff) break;
        if (c<32||(c>=0xd800&&c<=0xdfff)||c=='/'||c=='\\') { name->enabled=false; break; }
        name->codes[(part-1)*13+i]=(uint16_t)c;
    }
}
static bool named(struct long_name *name,const uint8_t *entry) {
    uint8_t sum=0;
    for (unsigned i=0;i<11;++i) sum=(uint8_t)((sum>>1)+(sum<<7)+entry[i]);
    if (!name->enabled||name->next||name->sum!=sum||!name->codes[0]) return false;
    size_t pos=0;
    for (unsigned i=0;i<65&&name->codes[i];++i) {
        unsigned c=name->codes[i];
        if (c>=0x800) {
            name->text[pos++]=(char)(0xe0|(c>>12));
            name->text[pos++]=(char)(0x80|((c>>6)&63));
        } else if (c>=128) name->text[pos++]=(char)(0xc0|(c>>6));
        name->text[pos++]=(char)(c<128?c:0x80|(c&63));
    }
    name->text[pos]=0;
    return true;
}
static bool read_file_range(const struct fat16 *fs,unsigned cluster,size_t offset,uint8_t *out,size_t size) {
    size_t per_cluster=fs->per_cluster*SECTOR;
    for (;size&&offset>=per_cluster;offset-=per_cluster) {
        if (!valid_cluster(fs,cluster)) return false;
        cluster=next_cluster(fs,cluster);
    }
    uint8_t sector[SECTOR];
    size_t remaining=size;
    while (remaining&&valid_cluster(fs,cluster)) {
        uint32_t lba=cluster_lba(fs,cluster);
        for (unsigned i=(unsigned)(offset/SECTOR);i<fs->per_cluster&&remaining;++i) {
            if (!read_sector(lba+i,sector)) return false;
            unsigned start=(unsigned)(offset%SECTOR);
            size_t chunk=remaining<SECTOR-start?remaining:SECTOR-start;
            memcpy(out,sector+start,chunk);
            out+=chunk; remaining-=chunk; offset=0;
        }
        if (remaining) cluster=next_cluster(fs,cluster);
    }
    return !remaining;
}
static bool read_file(const struct fat16 *fs,unsigned cluster,uint8_t *out,size_t size) {
    return read_file_range(fs,cluster,0,out,size);
}
static struct fat16 volume;
static unsigned folders[12], depth, disk_count, free_hint=2;
static char folder_names[12][64];
static bool mounted, exfat;
static struct exfat_node exfat_folders[12], exfat_items[1024], exfat_clipboard, exfat_clipboard_dir;
struct dir_pos { uint32_t sector; uint8_t slot; };
struct disk_item {
    struct file file;
    char name[64];
    uint8_t raw[32];
    struct dir_pos pos, aliases[5];
    unsigned alias_count;
};
static struct disk_item items[1024], clipboard;
static bool has_clipboard;
static uint8_t file_buffer[2*1024*1024];

struct directory {
    const struct fat16 *fs;
    unsigned cluster, index, visited;
    uint8_t bytes[SECTOR];
    bool failed;
};
static void start_directory(struct directory *dir,unsigned cluster) {
    *dir=(struct directory){.fs=&volume,.cluster=cluster};
}
static const uint8_t *directory_next(struct directory *dir,struct dir_pos *pos) {
    if (dir->failed) return NULL;
    if (dir->index==16*dir->fs->per_cluster) {
        dir->index=0;
        dir->cluster=next_cluster(dir->fs,dir->cluster);
        ++dir->visited;
    }
    if (dir->cluster>=0xfff8) return NULL;
    if (!valid_cluster(dir->fs,dir->cluster)||dir->visited>dir->fs->last_cluster) {
        dir->failed=true;
        return NULL;
    }
    uint32_t sector=cluster_lba(dir->fs,dir->cluster)+dir->index/16;
    unsigned slot=dir->index++%16;
    if (!slot&&!read_sector(sector,dir->bytes)) { dir->failed=true; return NULL; }
    *pos=(struct dir_pos){sector,slot};
    return dir->bytes+slot*32;
}
static void put16(uint8_t *out,unsigned n) { out[0]=(uint8_t)n; out[1]=(uint8_t)(n>>8); }
static bool same_pos(struct dir_pos a,struct dir_pos b) { return a.sector==b.sector&&a.slot==b.slot; }
static bool set_fat(unsigned cluster,unsigned value) {
    uint8_t sector[SECTOR];
    for (unsigned copy=0;copy<volume.copies;++copy) {
        uint32_t lba=volume.fat+copy*volume.fat_size+cluster/256;
        if (!read_sector(lba,sector)) return false;
        put16(sector+2*(cluster%256),value);
        if (!write_sector(lba,sector)) return false;
    }
    return true;
}
static void release_chain(unsigned cluster) {
    for (unsigned i=0;i<=volume.last_cluster&&valid_cluster(&volume,cluster);++i) {
        unsigned next=next_cluster(&volume,cluster);
        if (!set_fat(cluster,0)) return;
        cluster=next;
    }
}
static unsigned reserve_cluster(void) {
    uint8_t sector[SECTOR];
    uint32_t loaded=UINT32_MAX;
    for (unsigned tested=0;tested<volume.last_cluster-1;++tested) {
        unsigned cluster=free_hint++;
        if (free_hint>volume.last_cluster) free_hint=2;
        uint32_t block=volume.fat+cluster/256;
        if (block!=loaded) {
            if (!read_sector(block,sector)) return 0;
            loaded=block;
        }
        if (!le16(sector+2*(cluster%256))) return set_fat(cluster,0xffff)?cluster:0;
    }
    return 0;
}
static bool clear_cluster(unsigned cluster) {
    uint8_t zero[SECTOR]={0};
    uint32_t lba=cluster_lba(&volume,cluster);
    for (unsigned i=0;i<volume.per_cluster;++i) if (!write_sector(lba+i,zero)) return false;
    return true;
}
static bool dir_write(struct dir_pos pos,const uint8_t *entry,bool delete_entry) {
    uint8_t sector[SECTOR];
    if (!read_sector(pos.sector,sector)) return false;
    uint8_t *target=sector+pos.slot*32;
    if (delete_entry) target[0]=0xe5;
    else memcpy(target,entry,32);
    return write_sector(pos.sector,sector);
}
static bool unlink_entry(const struct disk_item *item) {
    if (!dir_write(item->pos,NULL,true)) return false;
    for (unsigned i=0;i<item->alias_count;++i) (void)dir_write(item->aliases[i],NULL,true);
    return true;
}
static bool still_present(const struct disk_item *item) {
    uint8_t sector[SECTOR];
    return read_sector(item->pos.sector,sector)&&!memcmp(sector+item->pos.slot*32,item->raw,32);
}
static uint8_t short_sum(const uint8_t *entry) {
    uint8_t sum=0;
    for (unsigned i=0;i<11;++i) sum=(uint8_t)((sum>>1)+(sum<<7)+entry[i]);
    return sum;
}
static bool utf16_name(const char *text,uint16_t out[64],unsigned *length) {
    unsigned used=0;
    if (!*text||*text==' '||*text=='.') return false;
    while (*text) {
        unsigned c=(uint8_t)*text++;
        if (c>=0xc2&&c<=0xdf&&((uint8_t)*text&0xc0)==0x80)
            c=((c&31)<<6)|((uint8_t)*text++&63);
        else if (c>=0xe0&&c<=0xef&&((uint8_t)text[0]&0xc0)==0x80&&((uint8_t)text[1]&0xc0)==0x80) {
            c=((c&15)<<12)|(((uint8_t)text[0]&63)<<6)|((uint8_t)text[1]&63);
            text+=2;
            if (c<0x800||(c>=0xd800&&c<=0xdfff)) return false;
        } else if (c>=128) return false;
        if (c<32||c==127||c=='"'||c=='*'||c=='/'||c==':'||c=='<'||c=='>'||c=='?'||
            c=='\\'||c=='|'||used>=60) return false;
        out[used++]=(uint16_t)c;
    }
    if (out[used-1]==' '||out[used-1]=='.') return false;
    *length=used;
    return true;
}
static bool equal_filename(const char *a,const char *b) {
    while (*a&&lower((uint8_t)*a)==lower((uint8_t)*b)) ++a,++b;
    return !*a&&!*b;
}
static void disk_refresh(void) {
    disk_count=0;
    if (!mounted) return;
    if (exfat) {
        uint64_t cursor=0;
        while (disk_count<sizeof(items)/sizeof(*items)&&
               exfat_entry(&exfat_folders[depth],&cursor,&exfat_items[disk_count],items[disk_count].name)) {
            struct disk_item *item=&items[disk_count];
            struct exfat_node *node=&exfat_items[disk_count++];
            item->file=(struct file){item->name,NULL,node->length>SIZE_MAX?SIZE_MAX:(size_t)node->length};
        }
        return;
    }
    struct directory dir;
    start_directory(&dir,folders[depth]);
    struct long_name name={0};
    struct dir_pos aliases[5], pos;
    unsigned parts=0;
    const uint8_t *entry;
    while (disk_count<sizeof(items)/sizeof(*items)&&(entry=directory_next(&dir,&pos))) {
        if (!entry[0]) break;
        if (entry[0]==0xe5) { name.enabled=false; parts=0; continue; }
        if (entry[11]==15) {
            if (entry[0]&64) parts=0;
            name_part(&name,entry);
            if (parts<5) aliases[parts++]=pos;
            continue;
        }
        if (!(entry[11]&8)&&entry[0]!='.') {
            struct disk_item *item=&items[disk_count++];
            if (named(&name,entry)&&strlen(name.text)<sizeof(item->name)) {
                strcopy(item->name,name.text,sizeof(item->name));
                memcpy(item->aliases,aliases,parts*sizeof(*aliases));
                item->alias_count=parts;
            } else {
                short_name(entry,item->name);
                item->alias_count=0;
            }
            item->pos=pos;
            memcpy(item->raw,entry,32);
            item->file=(struct file){item->name,NULL,le32(entry+28)};
        }
        name.enabled=false;
        parts=0;
    }
}

void disk_load_apps(void) {
    uint8_t mbr[SECTOR];
    if (!disk_probe()||!read_sector(0,mbr)) return;
    if (mbr[466]==0x07) {
        uint32_t start=le32(mbr+470), length=le32(mbr+474);
        if (!start||start>=active_disk.sectors||length>active_disk.sectors-start||
            !exfat_mount(start,length,read_sector,write_sector,&exfat_folders[0])) return;
        exfat_set_bulk_reader(read_sectors);
        exfat=true;
    } else {
        if (!fat16_open(&volume)) return;
        folders[0]=apps_dir(&volume);
        if (!valid_cluster(&volume,folders[0])) return;
    }
    strcopy(folder_names[0],"apps",sizeof(folder_names[0]));
    mounted=true;
    disk_refresh();
}
bool disk_available(void) { return mounted; }
const struct file *disk_file_at(unsigned i) { return i<disk_count?&items[i].file:NULL; }
bool disk_is_directory(unsigned i) { return i<disk_count&&(exfat?exfat_items[i].directory:(items[i].raw[11]&0x10)!=0); }
const char *disk_directory_name(void) { return folder_names[depth]; }
bool disk_guest_cwd(char *path,size_t size) {
    if (!size) return false;
    size_t used=0;
    for (unsigned i=1;i<=depth;++i) {
        size_t length=strlen(folder_names[i]);
        if (length+(i>1)>=size-used) return false;
        if (i>1) path[used++]='/';
        memcpy(path+used,folder_names[i],length);
        used+=length;
    }
    path[used]=0;
    return true;
}
static enum guest_disk_result guest_parent(const char *path,struct exfat_node *parent,char name[64]) {
    if (!mounted||!exfat) return GUEST_DISK_UNAVAILABLE;
    *parent=exfat_folders[0];
    for (;;) {
        unsigned length=0;
        while (path[length]&&path[length]!='/') {
            if (length==63) return GUEST_DISK_BAD_PATH;
            ++length;
        }
        memcpy(name,path,length);
        name[length]=0;
        if (!path[length]) return GUEST_DISK_OK;
        struct exfat_node directory;
        if (!length||!exfat_find(parent,name,&directory)||!directory.directory) return GUEST_DISK_MISSING_PARENT;
        *parent=directory;
        path+=length+1;
        if (!*path) return GUEST_DISK_BAD_PATH;
    }
}
enum guest_disk_result disk_guest_stat(const char *path,struct exfat_node *node,uint32_t *parent_cluster) {
    struct exfat_node parent;
    char name[64];
    enum guest_disk_result result=guest_parent(path,&parent,name);
    if (result!=GUEST_DISK_OK) return result;
    if (!*name) *node=parent;
    else if (!exfat_find(&parent,name,node)) return GUEST_DISK_MISSING;
    if (parent_cluster) *parent_cluster=parent.cluster;
    return GUEST_DISK_OK;
}
enum guest_disk_result disk_guest_mkdir(const char *path) {
    struct exfat_node parent,existing;
    char name[64];
    enum guest_disk_result result=guest_parent(path,&parent,name);
    if (result!=GUEST_DISK_OK) return result;
    if (!*name||exfat_find(&parent,name,&existing)) return GUEST_DISK_EXISTS;
    if (!exfat_mkdir(&parent,name,NULL)||!flush_disk()) return GUEST_DISK_IO;
    disk_refresh();
    return GUEST_DISK_OK;
}
static bool system_folder_name(const char *name) {
    return equal_filename(name,"Desktop")||equal_filename(name,"Trash")||
           equal_filename(name,"Packages")||equal_filename(name,"Downloads")||equal_filename(name,"Web");
}
enum guest_disk_result disk_guest_remove(const char *path,bool directory) {
    struct exfat_node parent,node;
    char name[64];
    enum guest_disk_result result=guest_parent(path,&parent,name);
    if (result!=GUEST_DISK_OK) return result;
    if (!*name) return GUEST_DISK_DENIED;
    if (!exfat_find(&parent,name,&node)) return GUEST_DISK_MISSING;
    if (node.directory!=directory) return directory?GUEST_DISK_NOT_DIRECTORY:GUEST_DISK_DENIED;
    if (directory) {
        if (parent.cluster==exfat_folders[0].cluster&&system_folder_name(name)) return GUEST_DISK_DENIED;
        for (unsigned i=0;i<=depth;++i)
            if (node.cluster==exfat_folders[i].cluster) return GUEST_DISK_BUSY;
        if (!exfat_empty(&node)) return GUEST_DISK_NOT_EMPTY;
    } else if (node.attributes&1) return GUEST_DISK_DENIED;
    if (!exfat_unlink(&parent,&node)||!flush_disk()) {
        disk_refresh();
        return GUEST_DISK_IO;
    }
    if (has_clipboard&&exfat_clipboard_dir.cluster==parent.cluster&&exfat_clipboard.entry==node.entry)
        has_clipboard=false;
    exfat_release(&node);
    bool flushed=flush_disk();
    disk_refresh();
    return flushed?GUEST_DISK_OK:GUEST_DISK_IO;
}
bool disk_can_go_up(void) { return depth!=0; }
bool disk_back(void) {
    if (!depth) return false;
    --depth;
    disk_refresh();
    return true;
}
bool disk_enter(unsigned i) {
    if (!disk_is_directory(i)||depth+1>=sizeof(folders)/sizeof(*folders)) return false;
    if (exfat) exfat_folders[depth+1]=exfat_items[i];
    else {
        unsigned cluster=le16(items[i].raw+26);
        if (!valid_cluster(&volume,cluster)) return false;
        folders[depth+1]=cluster;
    }
    ++depth;
    strcopy(folder_names[depth],items[i].name,sizeof(folder_names[0]));
    disk_refresh();
    return true;
}
bool disk_read_at(unsigned i,size_t offset,void *buffer,size_t size) {
    if (i>=disk_count||disk_is_directory(i)||offset>items[i].file.size||size>items[i].file.size-offset) return false;
    if (exfat) return exfat_read(&exfat_items[i],offset,buffer,size);
    return read_file_range(&volume,le16(items[i].raw+26),offset,buffer,size);
}
static uint8_t *disk_file_buffer(const char *name,size_t size) {
    if (size<=sizeof(file_buffer)) return file_buffer;
    size_t available;
    uint8_t *scratch=package_workspace(&available);
    return file_kind(name)==FILE_DEB&&size<=available?scratch:NULL;
}
const struct file *disk_open_file(unsigned i) {
    if (i>=disk_count||disk_is_directory(i)) return NULL;
    struct disk_item *item=&items[i];
    uint8_t *buffer=disk_file_buffer(item->name,item->file.size);
    if (!buffer||!disk_read_at(i,0,buffer,item->file.size)) return NULL;
    item->file.data=buffer;
    return &item->file;
}
static bool alias_used(const uint8_t alias[11]) {
    struct directory dir;
    start_directory(&dir,folders[depth]);
    struct dir_pos pos;
    const uint8_t *entry;
    while ((entry=directory_next(&dir,&pos))&&entry[0])
        if (entry[0]!=0xe5&&entry[11]!=15&&!memcmp(alias,entry,11)) return true;
    return dir.failed;
}
static bool make_alias(const char *name,uint8_t alias[11]) {
    const char *ext=NULL;
    for (const char *p=name;*p;++p) if (*p=='.') ext=p+1;
    for (unsigned num=1;num<10000;++num) {
        memset(alias,' ',11);
        unsigned n=num, count=0;
        uint8_t digits[4];
        do { digits[count++]=(uint8_t)('0'+n%10); n/=10; } while(n);
        unsigned prefix=7-count<5?7-count:5;
        memcpy(alias,"BASIC",prefix);
        alias[prefix++]='~';
        while (count) alias[prefix++]=digits[--count];
        for (unsigned i=0;ext&&i<3&&ext[i];++i) {
            char ch=lower((uint8_t)ext[i]);
            alias[8+i]=(uint8_t)(ch>='a'&&ch<='z'?ch-32:ch>='0'&&ch<='9'?ch:'_');
        }
        if (!alias_used(alias)) return true;
    }
    return false;
}
static bool directory_slots(unsigned needed,struct dir_pos slots[6]) {
    struct directory dir;
    start_directory(&dir,folders[depth]);
    unsigned found=0;
    struct dir_pos pos;
    const uint8_t *entry;
    bool past_end=false;
    unsigned last=dir.cluster;
    while ((entry=directory_next(&dir,&pos))) {
        last=dir.cluster;
        if (!entry[0]) past_end=true;
        if (!past_end&&entry[0]!=0xe5) { found=0; continue; }
        slots[found++]=pos;
        if (found==needed) return true;
    }
    if (dir.failed) return false;
    unsigned extra=reserve_cluster();
    if (!extra) return false;
    if (!clear_cluster(extra)||!set_fat(last,extra)) { release_chain(extra); return false; }
    for (unsigned i=found;i<needed;++i)
        slots[i]=(struct dir_pos){cluster_lba(&volume,extra),(uint8_t)(i-found)};
    return true;
}
static bool name_exists(const char *name,const struct disk_item *ignore) {
    struct directory dir;
    start_directory(&dir,folders[depth]);
    struct dir_pos pos;
    struct long_name long_entry={0};
    const uint8_t *entry;
    while ((entry=directory_next(&dir,&pos))&&entry[0]) {
        if (entry[0]==0xe5) { long_entry.enabled=false; continue; }
        if (entry[11]==15) { name_part(&long_entry,entry); continue; }
        if (!(entry[11]&8)&&(!ignore||!same_pos(ignore->pos,pos))) {
            char alias[13];
            short_name(entry,alias);
            if (equal_filename(alias,name)||(named(&long_entry,entry)&&equal_filename(long_entry.text,name)))
                return true;
        }
        long_entry.enabled=false;
    }
    return dir.failed;
}
static bool write_named_entry(const char *name,const uint8_t raw[32],struct disk_item *created) {
    uint16_t characters[64];
    unsigned length;
    if (!utf16_name(name,characters,&length)) return false;
    struct dir_pos slots[6];
    unsigned parts=(length+12)/13;
    uint8_t short_entry[32];
    memcpy(short_entry,raw,32);
    if (!make_alias(name,short_entry)||!directory_slots(parts+1,slots)) return false;
    uint8_t sum=short_sum(short_entry);
    unsigned written=0;
    while (written<parts) {
        static const uint8_t positions[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
        unsigned ordinal=parts-written;
        uint8_t entry[32]={0};
        entry[0]=(uint8_t)(ordinal|(written?0:64)); entry[11]=15; entry[13]=sum;
        for (unsigned i=0;i<13;++i) {
            unsigned index=(ordinal-1)*13+i;
            put16(entry+positions[i],index<length?characters[index]:index==length?0:0xffff);
        }
        if (!dir_write(slots[written],entry,false)) break;
        ++written;
    }
    if (written!=parts||!dir_write(slots[parts],short_entry,false)) {
        for (unsigned i=0;i<written;++i) (void)dir_write(slots[i],NULL,true);
        return false;
    }
    if (created) {
        created->pos=slots[parts];
        created->alias_count=parts;
        memcpy(created->aliases,slots,parts*sizeof(*slots));
    }
    return true;
}
static enum disk_result validate_new_name(const char *name,const struct disk_item *ignore) {
    uint16_t characters[64]; unsigned length;
    if (!utf16_name(name,characters,&length)) return DISK_BAD_NAME;
    return name_exists(name,ignore)?DISK_EXISTS:DISK_OK;
}
static enum disk_result changed(void) {
    bool flushed=flush_disk();
    disk_refresh();
    return flushed?DISK_OK:DISK_IO;
}

static bool exfat_folder(const struct exfat_node *parent,const char *name,bool create,struct exfat_node *node) {
    if (exfat_find(parent,name,node)) return node->directory;
    return create&&exfat_mkdir(parent,name,node);
}
static bool exfat_store(const struct exfat_node *dir,const char *name,const void *data,size_t bytes,bool replace) {
    struct exfat_node old, node, entry;
    bool exists=exfat_find(dir,name,&old);
    if (exists&&(!replace||old.directory)) return false;
    struct exfat_writer writer={0};
    if (!exfat_append(&writer,data,bytes)||!exfat_finish(&writer,&node)||!flush_disk()||
        !exfat_publish(dir,name,&node,&entry)) {
        exfat_abort(&writer);
        return false;
    }
    if (exists) {
        if (!flush_disk()||!exfat_unlink(dir,&old)) {
            if (exfat_unlink(dir,&entry)&&flush_disk()) exfat_abort(&writer);
            return false;
        }
        if (!flush_disk()) return false;
        exfat_release(&old);
    }
    return flush_disk();
}
bool disk_ensure_machine_id(void) {
    struct exfat_node etc,id;
    if (!mounted||!exfat||!exfat_folder(exfat_root(),"etc",true,&etc)) return false;
    if (exfat_find(&etc,"machine-id",&id)) return !id.directory&&id.length>=32;
    uint8_t bytes[16];
    char text[33];
    static const char digits[]="0123456789abcdef";
    security_nonce(bytes);
    bytes[6]=(bytes[6]&15)|0x40;
    bytes[8]=(bytes[8]&63)|0x80;
    for (unsigned i=0;i<16;i++) {
        text[i*2]=digits[bytes[i]>>4];
        text[i*2+1]=digits[bytes[i]&15];
    }
    text[32]='\n';
    return exfat_store(&etc,"machine-id",text,sizeof(text),false);
}
bool disk_system_stat(const char *path,struct exfat_node *node) {
    return mounted&&exfat&&exfat_find_path(path,node);
}
bool disk_system_file(const char *path,struct exfat_node *node) {
    return disk_system_stat(path,node)&&!node->directory;
}
static enum guest_disk_result system_parent(const char *path,struct exfat_node *parent,char name[64]) {
    if (!mounted||!exfat) return GUEST_DISK_UNAVAILABLE;
    if (!path||*path++!='/') return GUEST_DISK_BAD_PATH;
    *parent=*exfat_root();
    for (;;) {
        unsigned length=0;
        while (path[length]&&path[length]!='/') {
            if (length==63||path[length]=='\\') return GUEST_DISK_BAD_PATH;
            ++length;
        }
        if (!length||(length==1&&path[0]=='.')||
            (length==2&&path[0]=='.'&&path[1]=='.')) return GUEST_DISK_BAD_PATH;
        if (!path[length]) {
            memcpy(name,path,length);
            name[length]=0;
            return GUEST_DISK_OK;
        }
        char part[64];
        memcpy(part,path,length);
        part[length]=0;
        struct exfat_node directory;
        if (!parent->directory||!exfat_find(parent,part,&directory)) return GUEST_DISK_MISSING_PARENT;
        if (!directory.directory) return GUEST_DISK_NOT_DIRECTORY;
        *parent=directory;
        path+=length+1;
    }
}
enum guest_disk_result disk_system_mkdir(const char *path) {
    struct exfat_node parent,existing;
    char name[64];
    enum guest_disk_result result=system_parent(path,&parent,name);
    if (result!=GUEST_DISK_OK) return result;
    if (exfat_find(&parent,name,&existing)) return GUEST_DISK_EXISTS;
    if (!exfat_mkdir(&parent,name,NULL)||!flush_disk()) return GUEST_DISK_IO;
    disk_refresh();
    return GUEST_DISK_OK;
}
/* Remove only the empty, identity-checked temporary directory requested by
   the native guest filesystem. The caller must also check RAM-only children
   and live directory handles that aren't represented on disk. */
enum guest_disk_result disk_system_rmdir(const char *path,uint32_t expected_cluster) {
    if(!path||!starts(path,"/tmp/")||!expected_cluster)return GUEST_DISK_DENIED;
    struct exfat_node parent,node;
    char name[64];
    enum guest_disk_result result=system_parent(path,&parent,name);
    if(result!=GUEST_DISK_OK)return result;
    if(!exfat_find(&parent,name,&node))return GUEST_DISK_MISSING;
    if(!node.directory)return GUEST_DISK_NOT_DIRECTORY;
    if(node.cluster!=expected_cluster)return GUEST_DISK_DENIED;
    for(unsigned i=0;i<=depth;i++)if(node.cluster==exfat_folders[i].cluster)return GUEST_DISK_BUSY;
    if(!exfat_empty(&node))return GUEST_DISK_NOT_EMPTY;
    if(!exfat_unlink(&parent,&node)||!flush_disk()){disk_refresh();return GUEST_DISK_IO;}
    if(has_clipboard&&exfat_clipboard_dir.cluster==parent.cluster&&exfat_clipboard.entry==node.entry)has_clipboard=false;
    exfat_release(&node);
    bool flushed=flush_disk();disk_refresh();
    return flushed?GUEST_DISK_OK:GUEST_DISK_IO;
}
bool disk_install_opt(const struct file *file) {
    const char *path=file->name;
    if (!exfat||(!starts(path,"opt/")&&!starts(path,"usr/")&&!starts(path,"etc/")&&
        !starts(path,"lib/")&&!starts(path,"lib64/")&&!starts(path,"bin/")&&!starts(path,"sbin/"))) return false;
    struct exfat_node dir=*exfat_root(),parent;
    bool have_parent=false;
    for (;;) {
        char part[64];
        unsigned n=0;
        while (*path&&*path!='/') {
            if (n+1>=sizeof(part)||*path=='\\') return false;
            part[n++]=*path++;
        }
        part[n]=0;
        if (!n||eq(part,".")||eq(part,"..")) return false;
        struct exfat_node child;
        if (!*path) {
            if (!exfat_find(&dir,part,&child))
                return exfat_reserve_directory_entry(have_parent?&parent:NULL,&dir,part)&&
                       exfat_store(&dir,part,file->data,file->size,false);
            if (child.directory||child.length!=file->size) return false;
            uint8_t block[4096];
            for (size_t off=0;off<file->size;) {
                size_t len=file->size-off;
                if (len>sizeof(block)) len=sizeof(block);
                if (!exfat_read(&child,off,block,len)||memcmp(block,file->data+off,len)) return false;
                off+=len;
            }
            return true;
        }
        if (!exfat_find(&dir,part,&child)&&
            (!exfat_reserve_directory_entry(have_parent?&parent:NULL,&dir,part)||!exfat_mkdir(&dir,part,&child))) return false;
        if (!child.directory) return false;
        parent=dir;have_parent=true;dir=child;
        ++path;
    }
}
static enum disk_result exfat_move_entry(const struct exfat_node *from,const struct exfat_node *to,
                                         const struct exfat_node *node,const char *name) {
    struct exfat_node target, created;
    if (exfat_find(to,name,&target)&&(from->cluster!=to->cluster||node->entry!=target.entry)) return DISK_EXISTS;
    if (!exfat_publish_from(from,to,name,node,&created)) return DISK_IO;
    if (!flush_disk()||!exfat_unlink(from,node)) {
        (void)exfat_unlink(to,&created);
        (void)flush_disk();
        disk_refresh();
        return DISK_IO;
    }
    if (has_clipboard&&exfat_clipboard_dir.cluster==from->cluster&&exfat_clipboard.entry==node->entry)
        has_clipboard=false;
    return changed();
}
enum guest_disk_result disk_guest_attributes(const char *path,unsigned attrs) {
    struct exfat_node parent,node;
    char name[64];
    enum guest_disk_result result=guest_parent(path,&parent,name);
    if (result!=GUEST_DISK_OK) return result;
    if (!*name) return GUEST_DISK_DENIED;
    if (!exfat_find(&parent,name,&node)) return GUEST_DISK_MISSING;
    if (!exfat_attributes(&parent,&node,attrs)) return GUEST_DISK_IO;
    return changed()==DISK_OK?GUEST_DISK_OK:GUEST_DISK_IO;
}
enum guest_disk_result disk_guest_move(const char *path,const char *target) {
    struct exfat_node from,to,node;
    char src[64],dst[64];
    enum guest_disk_result result=guest_parent(path,&from,src);
    if (result!=GUEST_DISK_OK) return result;
    result=guest_parent(target,&to,dst);
    if (result!=GUEST_DISK_OK) return result;
    if (!*src||!*dst) return GUEST_DISK_DENIED;
    if (!exfat_find(&from,src,&node)) return GUEST_DISK_MISSING;
    if (node.directory) return GUEST_DISK_DENIED;
    enum disk_result moved=exfat_move_entry(&from,&to,&node,dst);
    return moved==DISK_OK?GUEST_DISK_OK:moved==DISK_EXISTS?GUEST_DISK_EXISTS:GUEST_DISK_IO;
}
enum disk_result disk_mkdir(const char *name) {
    if (exfat) {
        struct exfat_node found;
        if (exfat_find(&exfat_folders[depth],name,&found)) return DISK_EXISTS;
        if (!exfat_mkdir(&exfat_folders[depth],name,NULL)) return DISK_IO;
        return changed();
    }
    if (!mounted||disk_count>=sizeof(items)/sizeof(*items)) return DISK_IO;
    enum disk_result available=validate_new_name(name,NULL);
    if (available!=DISK_OK) return available;
    unsigned cluster=reserve_cluster();
    if (!cluster) return DISK_IO;
    uint8_t first[SECTOR]={0}, raw[32]={0};
    memcpy(first,".          ",11);
    memcpy(first+32,"..         ",11);
    first[11]=first[43]=raw[11]=0x10;
    /* FAT stores dates starting at 1980-01-01; zero is not a valid date. */
    put16(first+24,0x21); put16(first+56,0x21); put16(raw+24,0x21);
    put16(first+26,cluster);
    put16(first+58,folders[depth]);
    put16(raw+26,cluster);
    if (!clear_cluster(cluster)||!write_sector(cluster_lba(&volume,cluster),first)||
        !write_named_entry(name,raw,NULL)) { release_chain(cluster); return DISK_IO; }
    return changed();
}
static bool system_folder(unsigned index) {
    return depth==0&&disk_is_directory(index)&&system_folder_name(items[index].name);
}
enum disk_result disk_rename(unsigned i,const char *name) {
    if (exfat) {
        if (i>=disk_count) return DISK_IO;
        if (system_folder(i)) return DISK_BAD_NAME;
        if (eq(items[i].name,name)) return DISK_OK;
        return exfat_move_entry(&exfat_folders[depth],&exfat_folders[depth],&exfat_items[i],name);
    }
    if (i>=disk_count||!still_present(&items[i])) return DISK_IO;
    if (system_folder(i)) return DISK_BAD_NAME;
    struct disk_item *item=&items[i], replacement={0};
    if (eq(item->name,name)) return DISK_OK;
    enum disk_result available=validate_new_name(name,item);
    if (available!=DISK_OK) return available;
    if (!write_named_entry(name,item->raw,&replacement)) return DISK_IO;
    if (!unlink_entry(item)) { (void)unlink_entry(&replacement); return DISK_IO; }
    if (has_clipboard&&same_pos(clipboard.pos,item->pos)) has_clipboard=false;
    return changed();
}
enum disk_result disk_remove(unsigned i) {
    if (exfat) {
        if (i>=disk_count) return DISK_IO;
        if (system_folder(i)) return DISK_BAD_NAME;
        const struct exfat_node *node=&exfat_items[i], *parent=&exfat_folders[depth];
        if (node->directory&&!exfat_empty(node)) return DISK_NOT_EMPTY;
        if (!exfat_unlink(parent,node)||!flush_disk()) return DISK_IO;
        if (has_clipboard&&exfat_clipboard_dir.cluster==parent->cluster&&exfat_clipboard.entry==node->entry)
            has_clipboard=false;
        exfat_release(node);
        return changed();
    }
    if (i>=disk_count||!still_present(&items[i])) return DISK_IO;
    if (system_folder(i)) return DISK_BAD_NAME;
    const struct disk_item *item=&items[i];
    unsigned cluster=le16(item->raw+26);
    if (disk_is_directory(i)) {
        struct directory dir;
        start_directory(&dir,cluster);
        struct dir_pos pos;
        const uint8_t *entry;
        while ((entry=directory_next(&dir,&pos))&&entry[0])
            if (entry[0]!=0xe5&&entry[0]!='.'&&entry[11]!=15) return DISK_NOT_EMPTY;
        if (dir.failed) return DISK_IO;
    }
    if (!unlink_entry(item)) return DISK_IO;
    if (has_clipboard&&same_pos(clipboard.pos,item->pos)) has_clipboard=false;
    release_chain(cluster);
    return changed();
}
bool disk_copy(unsigned i) {
    if (i>=disk_count||disk_is_directory(i)) return false;
    if (exfat) { exfat_clipboard=exfat_items[i]; exfat_clipboard_dir=exfat_folders[depth]; }
    clipboard=items[i];
    has_clipboard=true;
    return true;
}
bool disk_has_clipboard(void) { return has_clipboard; }
static bool duplicate_data(unsigned source,uint32_t size,unsigned *first) {
    *first=0;
    uint8_t bytes[SECTOR];
    unsigned previous=0;
    while (size) {
        if (!valid_cluster(&volume,source)) return false;
        unsigned cluster=reserve_cluster();
        if (!cluster) return false;
        if (previous&&!set_fat(previous,cluster)) { release_chain(cluster); return false; }
        if (!previous) *first=cluster;
        previous=cluster;
        uint32_t src=cluster_lba(&volume,source), dst=cluster_lba(&volume,cluster);
        for (unsigned i=0;i<volume.per_cluster;++i) {
            if (size) {
                if (!read_sector(src+i,bytes)) return false;
                unsigned used=size<SECTOR?size:SECTOR;
                memset(bytes+used,0,SECTOR-used);
                size-=used;
            } else memset(bytes,0,sizeof(bytes));
            if (!write_sector(dst+i,bytes)) return false;
        }
        if (size) source=next_cluster(&volume,source);
    }
    return true;
}
static void numbered_name(char name[64],const char *stem,const char *extension,unsigned number) {
    strcopy(name,stem,57-strlen(extension));
    size_t end=strlen(name);
    name[end++]='-'; name[end++]=(char)('0'+number/100);
    name[end++]=(char)('0'+number/10%10); name[end++]=(char)('0'+number%10);
    strcopy(name+end,extension,64-end);
}
static void name_parts(const char *name,char stem[64],char extension[11]) {
    extension[0]=0;
    strcopy(stem,name,64);
    for (size_t i=strlen(stem);i>1;--i) if (stem[i-1]=='.') {
        strcopy(extension,stem+i-1,11);
        stem[i-1]=0;
        return;
    }
}
static bool exfat_unique_name(const struct exfat_node *dir,char name[64]) {
    char stem[64], extension[11];
    name_parts(name,stem,extension);
    struct exfat_node existing;
    for (unsigned i=1;i<1000&&exfat_find(dir,name,&existing);++i)
        numbered_name(name,stem,extension,i);
    return !exfat_find(dir,name,&existing);
}
static enum disk_result exfat_paste(void) {
    struct exfat_node node;
    if (!has_clipboard||!exfat_find(&exfat_clipboard_dir,clipboard.name,&node)||
        node.entry!=exfat_clipboard.entry||node.cluster!=exfat_clipboard.cluster) return DISK_IO;
    char name[64];
    strcopy(name,clipboard.name,sizeof(name));
    if (!exfat_unique_name(&exfat_folders[depth],name)) return DISK_EXISTS;
    struct exfat_writer writer={0};
    if (!exfat_duplicate(&node,&writer)||!exfat_finish(&writer,&node)||!flush_disk()||
        !exfat_publish(&exfat_folders[depth],name,&node,NULL)) {
        exfat_abort(&writer);
        return DISK_IO;
    }
    return changed();
}
enum disk_result disk_paste(void) {
    if (exfat) return exfat_paste();
    if (!has_clipboard||disk_count>=sizeof(items)/sizeof(*items)) return DISK_IO;
    if (!still_present(&clipboard)) { has_clipboard=false; return DISK_IO; }
    char name[64];
    strcopy(name,clipboard.name,sizeof(name));
    if (name_exists(name,NULL)) {
        const char *extension="";
        for (const char *p=clipboard.name;*p;++p) if (*p=='.') extension=p;
        if (strlen(extension)>8) extension="";
        unsigned attempt;
        for (attempt=0;attempt<90;++attempt) {
            char stem[]="Copy-00";
            stem[5]=(char)('0'+attempt/10); stem[6]=(char)('0'+attempt%10);
            strcopy(name,stem,sizeof(name));
            strcopy(name+sizeof(stem)-1,extension,sizeof(name)-sizeof(stem)+1);
            if (!name_exists(name,NULL)) break;
        }
        if (attempt==90) return DISK_EXISTS;
    }
    uint8_t raw[32];
    memcpy(raw,clipboard.raw,32);
    unsigned first;
    if (!duplicate_data(le16(raw+26),le32(raw+28),&first)) { release_chain(first); return DISK_IO; }
    put16(raw+26,first);
    if (!write_named_entry(name,raw,NULL)) { release_chain(first); return DISK_IO; }
    return changed();
}

static unsigned find_disk_item(const char *name) {
    for (unsigned i=0;i<disk_count;++i) if (equal_filename(items[i].name,name)) return i;
    return disk_count;
}
static bool enter_or_create(const char *folder) {
    unsigned index=find_disk_item(folder);
    if (index==disk_count) {
        if (disk_mkdir(folder)!=DISK_OK) return false;
        index=find_disk_item(folder);
    }
    return disk_enter(index);
}
/* Resolve the disk-backed places without changing the caller's folder path. */
enum { PACKAGE_PLACE=DISK_DOWNLOADS+1, WEB_PLACE };
static const char *place_name(unsigned place) {
    static const char *const names[]={"apps","Desktop","Trash","Downloads","Packages","Web"};
    return names[place];
}
static unsigned place_cluster(unsigned place,bool create) {
    if (!mounted||exfat) return 0;
    if (place==DISK_APPS) return folders[0];
    unsigned saved=depth;
    const char *name=place_name(place);
    depth=0;
    disk_refresh();
    unsigned index=find_disk_item(name);
    if (index==disk_count&&create&&disk_mkdir(name)==DISK_OK) index=find_disk_item(name);
    unsigned cluster=disk_is_directory(index)?le16(items[index].raw+26):0;
    if (saved) { depth=saved; disk_refresh(); }
    return valid_cluster(&volume,cluster)?cluster:0;
}
static bool exfat_place(unsigned place,bool create,struct exfat_node *node) {
    if (place==DISK_APPS) { *node=exfat_folders[0]; return true; }
    return exfat_folder(&exfat_folders[0],place_name(place),create,node);
}
bool disk_visit(enum disk_place place) {
    if (exfat) {
        struct exfat_node node;
        if (!exfat_place(place,true,&node)) return false;
        depth=place!=DISK_APPS;
        exfat_folders[depth]=node;
        strcopy(folder_names[depth],place_name(place),sizeof(folder_names[depth]));
        disk_refresh();
        return flush_disk();
    }
    unsigned cluster=place_cluster(place,true);
    if (!cluster) return false;
    if (place==DISK_APPS) depth=0;
    else {
        depth=1;
        folders[depth]=cluster;
        strcopy(folder_names[depth],place_name(place),sizeof(folder_names[depth]));
    }
    disk_refresh();
    return true;
}
bool disk_in_trash(void) {
    return depth==1&&equal_filename(folder_names[1],"Trash");
}
unsigned disk_desktop_names(char (*names)[64],unsigned limit) {
    if (exfat) {
        struct exfat_node folder,node;
        if (!exfat_place(DISK_DESKTOP,false,&folder)) return 0;
        uint64_t cursor=0;
        unsigned count=0;
        while (count<limit&&exfat_entry(&folder,&cursor,&node,names[count])) ++count;
        return count;
    }
    unsigned cluster=place_cluster(DISK_DESKTOP,false);
    if (!cluster) return 0;
    unsigned saved=folders[depth];
    folders[depth]=cluster;
    disk_refresh();
    unsigned count=disk_count<limit?disk_count:limit;
    for (unsigned i=0;i<count;++i) strcopy(names[i],items[i].name,64);
    folders[depth]=saved;
    disk_refresh();
    return count;
}
enum disk_result disk_move(unsigned index,enum disk_place place) {
    if (exfat) {
        struct exfat_node target;
        if (index>=disk_count||disk_is_directory(index)||!exfat_place(place,true,&target)) return DISK_IO;
        if (target.cluster==exfat_folders[depth].cluster) return DISK_OK;
        return exfat_move_entry(&exfat_folders[depth],&target,&exfat_items[index],items[index].name);
    }
    if (index>=disk_count||disk_is_directory(index)||!still_present(&items[index])) return DISK_IO;
    struct disk_item source=items[index], created={0};
    unsigned destination=place_cluster(place,true);
    if (!destination) return DISK_IO;
    unsigned saved=folders[depth];
    if (saved==destination) return DISK_OK;

    folders[depth]=destination;
    disk_refresh();
    enum disk_result result=validate_new_name(source.name,NULL);
    if (result==DISK_OK) {
        uint8_t entry[32];
        memcpy(entry,source.raw,32);
        unsigned first;
        if (!duplicate_data(le16(entry+26),le32(entry+28),&first)) {
            release_chain(first);
            result=DISK_IO;
        } else {
            put16(entry+26,first);
            if (!write_named_entry(source.name,entry,&created)) {
                release_chain(first);
                result=DISK_IO;
            } else if (!flush_disk()||!unlink_entry(&source)) {
                if (unlink_entry(&created)) { (void)flush_disk(); release_chain(first); }
                result=DISK_IO;
            } else {
                if (has_clipboard&&same_pos(clipboard.pos,source.pos)) has_clipboard=false;
                if (flush_disk()) release_chain(le16(source.raw+26));
                else result=DISK_IO;
            }
        }
    }
    folders[depth]=saved;
    if (!flush_disk()) result=DISK_IO;
    disk_refresh();
    return result;
}
struct file_writer {
    unsigned first, last, sectors, buffered;
    uint32_t bytes;
    uint8_t tail[SECTOR];
};
static bool write_file_sector(struct file_writer *writer,const uint8_t *data) {
    if (!writer->last||writer->sectors==volume.per_cluster) {
        unsigned cluster=reserve_cluster();
        if (!cluster) return false;
        if (writer->last&&!set_fat(writer->last,cluster)) {
            release_chain(cluster);
            return false;
        }
        if (!writer->first) writer->first=cluster;
        writer->last=cluster;
        writer->sectors=0;
    }
    uint32_t lba=cluster_lba(&volume,writer->last)+writer->sectors;
    if (!write_sector(lba,data)) return false;
    ++writer->sectors;
    return true;
}
static bool append_file_bytes(struct file_writer *writer,const void *buffer,size_t bytes) {
    if (bytes>UINT32_MAX-writer->bytes) return false;
    writer->bytes+=(uint32_t)bytes;
    const uint8_t *data=buffer;
    while (bytes) {
        if (!writer->buffered&&bytes>=SECTOR) {
            if (!write_file_sector(writer,data)) return false;
            data+=SECTOR; bytes-=SECTOR;
        } else {
            size_t count=SECTOR-writer->buffered;
            if (count>bytes) count=bytes;
            memcpy(writer->tail+writer->buffered,data,count);
            writer->buffered+=(unsigned)count;
            data+=count; bytes-=count;
            if (writer->buffered==SECTOR) {
                if (!write_file_sector(writer,writer->tail)) return false;
                writer->buffered=0;
            }
        }
    }
    return true;
}
static bool finish_file_bytes(struct file_writer *writer) {
    if (!writer->buffered) return true;
    memset(writer->tail+writer->buffered,0,SECTOR-writer->buffered);
    return write_file_sector(writer,writer->tail);
}
static bool publish_file(const char *name,const struct file_writer *writer,struct disk_item *created) {
    uint8_t raw[32]={0};
    raw[11]=0x20;
    put16(raw+26,writer->first);
    put16(raw+24,0x21);
    put16(raw+28,writer->bytes);
    put16(raw+30,writer->bytes>>16);
    return write_named_entry(name,raw,created);
}
static bool write_win_file(const char *name,const uint8_t *data,size_t bytes,bool replace) {
    unsigned index=find_disk_item(name);
    struct disk_item *existing=index==disk_count?NULL:&items[index], created={0};
    if (existing&&(!replace||disk_is_directory(index))) return false;
    if (validate_new_name(name,existing)!=DISK_OK) return false;
    struct file_writer writer={0};
    if (!append_file_bytes(&writer,data,bytes)||!finish_file_bytes(&writer)||
        !publish_file(name,&writer,&created)) {
        release_chain(writer.first);
        return false;
    }
    if (existing) {
        if (!unlink_entry(existing)) {
            if (unlink_entry(&created)) release_chain(writer.first);
            return false;
        }
        if (has_clipboard&&same_pos(existing->pos,clipboard.pos)) has_clipboard=false;
        release_chain(le16(existing->raw+26));
    }
    return changed()==DISK_OK;
}
bool disk_web_history(void *record,size_t bytes,bool save) {
    if (exfat) {
        struct exfat_node folder, node;
        if (!exfat_place(WEB_PLACE,save,&folder)) return false;
        if (save) return exfat_store(&folder,"History.bin",record,bytes,true);
        return exfat_find(&folder,"History.bin",&node)&&!node.directory&&node.length==bytes&&
               exfat_read(&node,0,record,bytes);
    }
    unsigned cluster=place_cluster(WEB_PLACE,save);
    if (!cluster) return false;
    unsigned saved=folders[depth];
    folders[depth]=cluster;
    disk_refresh();
    bool okay;
    if (save) okay=write_win_file("History.bin",record,bytes,true);
    else {
        unsigned index=find_disk_item("History.bin");
        okay=index<disk_count&&!disk_is_directory(index)&&items[index].file.size==bytes&&
             read_file(&volume,le16(items[index].raw+26),record,bytes);
    }
    folders[depth]=saved;
    disk_refresh();
    return okay;
}
static struct file_writer download;
static struct exfat_writer exfat_download;
static struct exfat_node exfat_download_dir;
static unsigned download_directory;
bool disk_download_begin(char name[64]) {
    if (exfat) {
        struct exfat_node directory;
        if (exfat_download_dir.cluster||!exfat_place(DISK_DOWNLOADS,true,&directory)||
            !exfat_unique_name(&directory,name)) return false;
        exfat_download_dir=directory;
        exfat_download=(struct exfat_writer){0};
        return true;
    }
    if (download_directory) return false;
    unsigned cluster=place_cluster(DISK_DOWNLOADS,true);
    if (!cluster) return false;
    unsigned saved=folders[depth];
    folders[depth]=cluster;
    disk_refresh();
    char stem[64], ext[11]="";
    strcopy(stem,name,sizeof(stem));
    for (size_t i=strlen(stem);i>1;--i) if (stem[i-1]=='.') {
        strcopy(ext,stem+i-1,sizeof(ext));
        stem[i-1]=0;
        break;
    }
    for (unsigned i=1;i<1000&&name_exists(name,NULL);++i) {
        strcopy(name,stem,57-strlen(ext));
        size_t end=strlen(name);
        name[end++]='-'; name[end++]=(char)('0'+i/100);
        name[end++]=(char)('0'+i/10%10); name[end++]=(char)('0'+i%10);
        strcopy(name+end,ext,64-end);
    }
    bool okay=validate_new_name(name,NULL)==DISK_OK;
    folders[depth]=saved;
    disk_refresh();
    if (okay) {
        download=(struct file_writer){0};
        download_directory=cluster;
    }
    return okay;
}
bool disk_download_write(const void *data,size_t bytes) {
    if (exfat) return exfat_download_dir.cluster&&exfat_append(&exfat_download,data,bytes);
    return download_directory&&append_file_bytes(&download,data,bytes);
}
bool disk_download_end(const char *name,bool save) {
    if (exfat) {
        if (!exfat_download_dir.cluster) return false;
        struct exfat_node node, entry;
        bool published=save&&exfat_finish(&exfat_download,&node)&&flush_disk()&&
                       exfat_publish(&exfat_download_dir,name,&node,&entry);
        bool okay=published&&flush_disk();
        if (published&&!okay&&exfat_unlink(&exfat_download_dir,&entry)&&flush_disk()) published=false;
        if (!published) { exfat_abort(&exfat_download); (void)flush_disk(); }
        exfat_download_dir.cluster=0;
        disk_refresh();
        return okay;
    }
    if (!download_directory) return false;
    bool okay=false, referenced=false;
    if (save&&finish_file_bytes(&download)&&flush_disk()) {
        unsigned saved=folders[depth];
        folders[depth]=download_directory;
        struct disk_item created={0};
        referenced=validate_new_name(name,NULL)==DISK_OK&&publish_file(name,&download,&created);
        if (referenced) {
            okay=flush_disk();
            if (!okay&&unlink_entry(&created)&&flush_disk()) referenced=false;
        }
        folders[depth]=saved;
        disk_refresh();
    }
    if (!referenced&&download.first) {
        release_chain(download.first);
        (void)flush_disk();
    }
    download_directory=0;
    return okay;
}
void disk_restore_packages(void) {
    if (exfat) {
        struct exfat_node folder,node;
        if (!exfat_place(PACKAGE_PLACE,false,&folder)) return;
        uint64_t offset=0;
        char name[64];
        while (exfat_entry(&folder,&offset,&node,name)) {
            if (node.directory||node.length>SIZE_MAX||file_kind(name)!=FILE_DEB) continue;
            uint8_t *buffer=disk_file_buffer(name,(size_t)node.length);
            if (!buffer||!exfat_read(&node,0,buffer,(size_t)node.length)) continue;
            const struct file deb={name,buffer,(size_t)node.length};
            package_restore(&deb);
        }
        return;
    }
    unsigned cluster=place_cluster(PACKAGE_PLACE,false);
    if (!cluster) return;
    unsigned saved=folders[depth];
    folders[depth]=cluster;
    disk_refresh();
    for (unsigned i=0;i<disk_count;++i) {
        if (file_kind(items[i].name)!=FILE_DEB) continue;
        const struct file *file=disk_open_file(i);
        if (file) package_restore(file);
    }
    folders[depth]=saved;
    disk_refresh();
}
bool disk_save_package(const struct file *deb) {
    if (!deb) return false;
    if (exfat) {
        struct exfat_node dir;
        char name[64];
        strcopy(name,deb->name,sizeof(name));
        return exfat_place(PACKAGE_PLACE,true,&dir)&&exfat_unique_name(&dir,name)&&
               exfat_store(&dir,name,deb->data,deb->size,false);
    }
    unsigned cluster=place_cluster(PACKAGE_PLACE,true);
    if (!cluster) return false;
    unsigned saved=folders[depth];
    folders[depth]=cluster;
    disk_refresh();
    const char *name=deb->name;
    char alternate[]="package-000.deb";
    for (unsigned i=0;i<1000&&find_disk_item(name)<disk_count;++i) {
        alternate[8]=(char)('0'+i/100);
        alternate[9]=(char)('0'+i/10%10);
        alternate[10]=(char)('0'+i%10);
        name=alternate;
    }
    bool okay=write_win_file(name,deb->data,deb->size,false);
    folders[depth]=saved;
    disk_refresh();
    return okay;
}
static bool windows_path_piece(const char **path,char out[64]) {
    size_t n=0;
    while (**path&&**path!='/'&&**path!='\\') {
        if (n+1>=64) return false;
        out[n++]=*(*path)++;
    }
    out[n]=0;
    uint16_t pieces[64]; unsigned count;
    return utf16_name(out,pieces,&count);
}
static bool winapps_relative(const char *path,char file[64],bool directory) {
    if ((path[0]=='C'||path[0]=='c')&&path[1]==':'&&(path[2]=='\\'||path[2]=='/')) path+=3;
    if (!windows_path_piece(&path,file)) return false;
    if (!enter_or_create("Winapps")) return false;
    if (equal_filename(file,"Winapps")) {
        if (!*path) return directory;
        ++path;
        if (!windows_path_piece(&path,file)) return false;
    }
    while (*path) {
        if (!enter_or_create(file)) return false;
        ++path;
        if (!windows_path_piece(&path,file)) return false;
    }
    return true;
}
bool disk_winapps_save(const char *path,const uint8_t *data,size_t bytes,bool directory,bool replace) {
    if (!mounted||!*path||bytes>65536) return false;
    if (exfat) {
        if ((path[0]=='C'||path[0]=='c')&&path[1]==':'&&(path[2]=='\\'||path[2]=='/')) path+=3;
        struct exfat_node folder,next;
        char name[64];
        if (!windows_path_piece(&path,name)||!exfat_folder(&exfat_folders[0],"Winapps",true,&folder)) return false;
        if (equal_filename(name,"Winapps")) {
            if (!*path) return directory&&flush_disk();
            ++path;
            if (!windows_path_piece(&path,name)) return false;
        }
        while (*path) {
            if (!exfat_folder(&folder,name,true,&next)) return false;
            folder=next;
            ++path;
            if (!windows_path_piece(&path,name)) return false;
        }
        bool saved=directory?exfat_folder(&folder,name,true,&next)&&flush_disk():
                             exfat_store(&folder,name,data,bytes,replace);
        disk_refresh();
        return saved;
    }
    unsigned previous_depth=depth, previous_folders[sizeof(folders)/sizeof(*folders)];
    char previous_names[sizeof(folder_names)];
    memcpy(previous_folders,folders,sizeof(folders));
    memcpy(previous_names,folder_names,sizeof(folder_names));
    depth=0;
    disk_refresh();
    char name[64];
    bool okay=winapps_relative(path,name,directory);
    if (okay) {
        if (directory) {
            unsigned index=find_disk_item(name);
            okay=equal_filename(name,"Winapps")||disk_is_directory(index)||disk_mkdir(name)==DISK_OK;
        } else okay=write_win_file(name,data,bytes,replace);
    }
    depth=previous_depth;
    memcpy(folders,previous_folders,sizeof(folders));
    memcpy(folder_names,previous_names,sizeof(folder_names));
    disk_refresh();
    return okay;
}

bool disk_start_pins(void *pins,size_t bytes,bool save) {
    if (!mounted||!exfat) return false;
    struct exfat_node folder,node;
    if (!exfat_folder(exfat_root(),"BasicOS",save,&folder)) return false;
    if (save) return exfat_store(&folder,"Start.bin",pins,bytes,true);
    return exfat_find(&folder,"Start.bin",&node)&&!node.directory&&node.length==bytes&&exfat_read(&node,0,pins,bytes);
}
int disk_locate_app(const char *path) {
    if (!disk_visit(DISK_APPS)) return -1;
    for (;;) {
        unsigned n=0;
        while (path[n]&&path[n]!='/') ++n;
        if (!n||n>=64) return -1;
        unsigned i=0;
        while (i<disk_count&&(strlen(items[i].name)!=n||memcmp(path,items[i].name,n))) ++i;
        if (i==disk_count) return -1;
        if (!path[n]) return disk_is_directory(i)?-1:(int)i;
        if (!disk_enter(i)) return -1;
        path+=n+1;
    }
}
