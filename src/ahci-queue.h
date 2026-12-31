/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_AHCI_QUEUE_H
#define ORUX_AHCI_QUEUE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum {
    AHCI_QUEUE_SLOTS=8, AHCI_ROTATIONAL_QUEUE_SLOTS=2, AHCI_PRD_COUNT=8,
    AHCI_SECTOR_BYTES=512, AHCI_NCQ_MIN_SECTORS=1024,
    AHCI_NCQ_MIN_CHUNK=256, AHCI_NCQ_PRD_BYTES=128*1024,
    AHCI_SERIAL_PRD_BYTES=512*1024
};
struct ahci_prd {
    uint32_t data, data_high, unused, count;
};
struct ahci_queue_request {
    unsigned offset, sectors;
};
/* Contiguous read-many is a single DMA range; splitting it may cost
 * more than queueing saves. Calibrate on equal full-size requests,
 * using only the transfers the caller already requested. */
enum { AHCI_POLICY_SAMPLES=4, AHCI_POLICY_CALIBRATE=0,
       AHCI_POLICY_SERIAL=1, AHCI_POLICY_NCQ=2 };
struct ahci_read_policy {
    uint32_t elapsed[2];
    uint8_t samples[2], mode;
};
static inline bool ahci_policy_choose(const struct ahci_read_policy *p,bool full) {
    if(p->mode)return p->mode==AHCI_POLICY_NCQ;
    if(!full)return false;
    return p->samples[0]>p->samples[1];
}
static inline void ahci_policy_record(struct ahci_read_policy *p,bool queued,
                                      bool valid,uint64_t elapsed) {
    if(p->mode)return;
    if(!valid||elapsed>10000){p->mode=AHCI_POLICY_SERIAL;return;}
    unsigned which=queued?1u:0u;
    if(p->samples[which]>=AHCI_POLICY_SAMPLES)return;
    p->elapsed[which]+=(uint32_t)elapsed;
    ++p->samples[which];
    if(p->samples[0]==AHCI_POLICY_SAMPLES&&p->samples[1]==AHCI_POLICY_SAMPLES){
        /* Equal sizes and count. Require a clear benefit, not a tie
         * or sub-millisecond timing noise, to use more commands. */
        p->mode=p->elapsed[0]>=4&&p->elapsed[1]*10u<=p->elapsed[0]*9u
            ?AHCI_POLICY_NCQ:AHCI_POLICY_SERIAL;
    }
}


/* Both the HBA and the ATA device must advertise NCQ. Never use more
 * slots than either reports (or than the bounded local table pool). */
static inline unsigned ahci_queue_depth(uint32_t cap,uint16_t w75,uint16_t w76,bool extended) {
    if (!extended||!(cap&(UINT32_C(1)<<30))||!w76||w76==UINT16_MAX||!(w76&(1u<<8))
        ||w75==UINT16_MAX) return 0;
    unsigned host=((cap>>8)&31u)+1u,device=(w75&31u)+1u;
    unsigned depth=host<device?host:device;
    return depth<AHCI_QUEUE_SLOTS?depth:AHCI_QUEUE_SLOTS;
}
/* ATA IDENTIFY word 217 is the nominal media rotation rate:
 * 1 denotes non-rotating media, 0 or reserved values mean unknown.
 * Classify conservatively; a VM may report either kind regardless of
 * the physical host drive. Capability still wins over our policy. */
enum ahci_media_kind { AHCI_MEDIA_UNKNOWN, AHCI_MEDIA_ROTATING, AHCI_MEDIA_SOLID_STATE };
static inline enum ahci_media_kind ahci_media_kind(uint16_t rotation) {
    if (rotation==1u) return AHCI_MEDIA_SOLID_STATE;
    if (rotation>=0x401u&&rotation<=0xfffeu) return AHCI_MEDIA_ROTATING;
    return AHCI_MEDIA_UNKNOWN;
}
static inline unsigned ahci_media_queue_depth(unsigned supported,
                                               enum ahci_media_kind media,
                                               bool removable) {
    unsigned limit=media==AHCI_MEDIA_SOLID_STATE&&!removable
        ?AHCI_QUEUE_SLOTS:AHCI_ROTATIONAL_QUEUE_SLOTS;
    return supported<limit?supported:limit;
}
/* Partition an existing contiguous read into disjoint DMA slices. The
 * synchronous block ABI remains unchanged; the HBA executes a batch
 * before any of these slices are exposed to the caller. */
static inline unsigned ahci_plan_queue(unsigned sectors,unsigned depth,
                                       struct ahci_queue_request *requests) {
    if (sectors<AHCI_NCQ_MIN_SECTORS||depth<2||sectors>8192) return 0;
    unsigned slots=sectors/AHCI_NCQ_MIN_CHUNK;
    if (slots>depth) slots=depth;
    if (slots>AHCI_QUEUE_SLOTS) slots=AHCI_QUEUE_SLOTS;
    if (slots<2) return 0;
    unsigned offset=0;
    for (unsigned slot=0;slot<slots;++slot) {
        unsigned n=(sectors-offset)/(slots-slot);
        requests[slot]=(struct ahci_queue_request){offset,n};
        offset+=n;
    }
    return slots;
}
/* ATA48/FPDMA sector count lives in Features (low/high); tag lives in
 * Count[7:3]. DMA EXT uses Count low/high, ATA28 only Count low. */
static inline bool ahci_build_fis(uint8_t fis[64],uint8_t op,uint64_t lba,
                                  unsigned sectors,bool extended,bool queued,unsigned tag) {
    if (queued&&(op!=0x60||!extended||tag>=AHCI_QUEUE_SLOTS||!sectors||sectors>8192))
        return false;
    if (lba>=(extended?(UINT64_C(1)<<48):(UINT64_C(1)<<28))) return false;
    bool rw=op==0x25||op==0x35||op==0xc8||op==0xca;
    if ((rw||queued)&&(!sectors||sectors>(extended?8192u:256u)
        ||sectors>(extended?(UINT64_C(1)<<48):(UINT64_C(1)<<28))-lba)) return false;
    for (unsigned i=0;i<64;++i) fis[i]=0;
    fis[0]=0x27; fis[1]=0x80; fis[2]=op;
    fis[4]=(uint8_t)lba; fis[5]=(uint8_t)(lba>>8); fis[6]=(uint8_t)(lba>>16);
    fis[7]=0x40;
    if (extended) {
        fis[8]=(uint8_t)(lba>>24); fis[9]=(uint8_t)(lba>>32); fis[10]=(uint8_t)(lba>>40);
    } else fis[7]|=(uint8_t)((lba>>24)&15u);
    if (queued) {
        fis[3]=(uint8_t)sectors; fis[11]=(uint8_t)(sectors>>8);
        fis[12]=(uint8_t)(tag<<3);
    } else if (rw) {
        fis[12]=(uint8_t)sectors;
        if (extended) fis[13]=(uint8_t)(sectors>>8);
    }
    return true;
}
/* Deep queues normally use 128 KiB PRDs. A shallow-capacity HBA
 * might need larger segments to fit its slice into the eight PRDs. */
static inline unsigned ahci_queue_segment(unsigned sectors) {
    unsigned required=((sectors+AHCI_PRD_COUNT-1u)/AHCI_PRD_COUNT)*AHCI_SECTOR_BYTES;
    return required>AHCI_NCQ_PRD_BYTES?required:AHCI_NCQ_PRD_BYTES;
}
/* Static kernel bounce pages are identity-mapped and below 4 GiB.
 * Describe a contiguous slice as multiple disjoint physical segments;
 * never DMA to caller virtual addresses or let one PRD overrun a slice.
 * DBC is bytes-1 (even byte length, maximum 4 MiB), bit31 IOC unused. */
static inline unsigned ahci_build_prdt(struct ahci_prd entries[AHCI_PRD_COUNT],
                                      uint64_t base,unsigned bytes,unsigned max_segment) {
    if (!bytes||(base&1u)||(bytes&1u)||!max_segment||(max_segment&1u)
        ||max_segment>4u*1024u*1024u||base>UINT32_MAX
        ||(uint64_t)bytes>UINT64_C(0x100000000)-base) return 0;
    unsigned n=1u+(bytes-1u)/max_segment;
    if (n>AHCI_PRD_COUNT) return 0;
    for (unsigned i=0;i<n;++i) {
        unsigned chunk=bytes<max_segment?bytes:max_segment;
        entries[i]=(struct ahci_prd){.data=(uint32_t)base,.count=chunk-1u};
        base+=chunk; bytes-=chunk;
    }
    return n;
}
#endif
