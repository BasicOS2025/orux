/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_IDE_BM_PRD_H
#define ORUX_IDE_BM_PRD_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* PCI IDE bus master PRD: 32-bit physical address, 16-bit byte count
 * (zero represents 64 KiB), bit 31 marks the final descriptor. No
 * transfer region or descriptor table may straddle a 64 KiB boundary. */
struct ide_bm_prd { uint32_t base, flags; };
_Static_assert(sizeof(struct ide_bm_prd)==8,"PCI IDE PRD size");
static inline unsigned ide_bm_prds(struct ide_bm_prd *out,unsigned capacity,
                                    uint64_t address,size_t bytes) {
    if(!out||!capacity||!bytes||(address&1)||(bytes&1)||address>UINT32_MAX||
       bytes-1>UINT32_MAX-address)return 0;
    unsigned used=0;
    while(bytes){
        unsigned chunk=0x10000u-(unsigned)(address&0xffffu);
        if(chunk>bytes)chunk=(unsigned)bytes;
        if(used>=capacity)return 0;
        out[used++]=(struct ide_bm_prd){(uint32_t)address,chunk&0xffffu};
        address+=chunk;
        bytes-=chunk;
    }
    out[used-1].flags|=UINT32_C(0x80000000);
    return used;
}
static inline bool ide_bm_table_valid(uint64_t address,unsigned descriptors){
    if(!descriptors||descriptors>0x10000u/sizeof(struct ide_bm_prd)||
       address>UINT32_MAX||(address&3))return false;
    unsigned bytes=descriptors*sizeof(struct ide_bm_prd);
    return bytes<=0x10000u-(unsigned)(address&0xffffu)&&
           bytes-1<=UINT32_MAX-address;
}
/* IDENTIFY says DMA is supported and firmware already selected a DMA
 * mode. Do not change transfer timings on unknown physical chipsets. */
static inline bool ide_bm_selected(const uint16_t words[256]){
    return (words[49]&(1u<<8))&&
        ((((words[63]>>8)&words[63])&7u)||
        ((words[53]&4u)&&(((words[88]>>8)&words[88])&0x7fu)));
}
#endif
