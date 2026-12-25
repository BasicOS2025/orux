/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

/* 16 descriptors provide only about 24 KiB of full-MTU receive space,
   while multiple live TCP connections may burst before the guest runs.
   Keep the transmit ring unchanged; 128 RX slots add 224 KiB of buffers.
   8254x RDLEN is a multiple of 128 bytes (8 descriptors). */
enum { RX_SLOTS=128, TX_SLOTS=16, BUFFER_SIZE=2048 };
_Static_assert(RX_SLOTS%8==0&&TX_SLOTS%8==0,"E1000 descriptor alignment");
struct rx_descriptor {
    uint64_t address;
    uint16_t length, checksum;
    uint8_t status, errors;
    uint16_t special;
};
struct tx_descriptor {
    uint64_t address;
    uint16_t length;
    uint8_t offset, commands, status, checksum_start;
    uint16_t special;
};
_Static_assert(sizeof(struct rx_descriptor)==16&&sizeof(struct tx_descriptor)==16,"E1000 DMA layout");
static volatile struct rx_descriptor rx_ring[RX_SLOTS] __attribute__((aligned(128)));
static volatile struct tx_descriptor tx_ring[TX_SLOTS] __attribute__((aligned(128)));
static uint8_t rx_buffers[RX_SLOTS][BUFFER_SIZE] __attribute__((aligned(16)));
static uint8_t tx_buffers[TX_SLOTS][BUFFER_SIZE] __attribute__((aligned(16)));
static volatile uint32_t *registers;
static unsigned rx_slot,tx_slot;
static bool settled;

static uint32_t rd(unsigned reg) { return registers[reg/4]; }
static void wr(unsigned reg,uint32_t value) { registers[reg/4]=value; }
bool e1000_init(uint8_t mac[6]) {
    uint32_t device=pci_find(0x8086,0x100e);
    if (device==UINT32_MAX) return false;
    uint32_t bar=pci_read(device,0x10);
    if (!bar||(bar&7)||bar>UINT32_MAX-0x20000) return false;
    registers=(void *)(uintptr_t)(bar&~15u);
    pci_write(device,4,(pci_read(device,4)&0xffff)|6);
    wr(0xd8,UINT32_MAX);
    wr(0,rd(0)|(1u<<26));
    for (unsigned i=0;rd(0)&(1u<<26);++i) if (i==200000) return false;
    wr(0xd8,UINT32_MAX);
    (void)rd(0xc0);
    uint32_t lo=rd(0x5400), hi=rd(0x5404);
    if (!(hi&0x80000000)) {
        for (unsigned w=0;w<3;++w) {
            wr(0x14,1|(w<<8));
            for (unsigned i=0;!(rd(0x14)&16);++i) if (i==10000) return false;
            uint32_t value=rd(0x14)>>16;
            mac[2*w]=(uint8_t)value;
            mac[2*w+1]=(uint8_t)(value>>8);
        }
        lo=(uint32_t)le16(mac)|((uint32_t)le16(mac+2)<<16);
        hi=le16(mac+4)|0x80000000u;
        wr(0x5400,lo);
        wr(0x5404,hi);
    } else {
        for (unsigned i=0;i<4;++i) mac[i]=(uint8_t)(lo>>(8*i));
        mac[4]=(uint8_t)hi; mac[5]=(uint8_t)(hi>>8);
    }
    if ((!lo&&!(hi&65535))||(mac[0]&1)) return false;
    wr(0,rd(0)|0x40);
    for (unsigned i=0;i<RX_SLOTS;++i)
        rx_ring[i]=(struct rx_descriptor){.address=(uintptr_t)rx_buffers[i]};
    for (unsigned i=0;i<TX_SLOTS;++i)
        tx_ring[i]=(struct tx_descriptor){.address=(uintptr_t)tx_buffers[i],.status=1};
    wr(0x2800,(uint32_t)(uintptr_t)rx_ring); wr(0x2804,0);
    wr(0x2808,sizeof(rx_ring)); wr(0x2810,0); wr(0x2818,RX_SLOTS-1);
    wr(0x3800,(uint32_t)(uintptr_t)tx_ring); wr(0x3804,0);
    wr(0x3808,sizeof(tx_ring)); wr(0x3810,0); wr(0x3818,0);
    wr(0x0410,10|(8<<10)|(6<<20));
    wr(0x0400,(1u<<1)|(1u<<3)|(0x10u<<4)|(0x40u<<12));
    wr(0x0100,(1u<<1)|(1u<<15)|(1u<<26));
    return true;
}
void e1000_send(const uint8_t *data,size_t length) {
    if (length>BUFFER_SIZE) return;
    /* QEMU's E1000 keeps its receive queue paused for one second after RCTL changes. */
    if (!settled) { hardware_delay(1050); settled=true; }
    unsigned slot=tx_slot;
    for (unsigned i=0;!(tx_ring[slot].status&1);++i) if (i==100000) return;
    memcpy(tx_buffers[slot],data,length);
    tx_ring[slot].length=(uint16_t)length;
    tx_ring[slot].commands=0x0b;
    tx_ring[slot].status=0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    tx_slot=(slot+1)%TX_SLOTS;
    wr(0x3818,tx_slot);
}
size_t e1000_receive(uint8_t *data,size_t capacity) {
    unsigned slot=rx_slot;
    if (!(rx_ring[slot].status&1)) return 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    size_t length=rx_ring[slot].length;
    if (length>capacity||rx_ring[slot].errors||!(rx_ring[slot].status&2)) length=0;
    if (length) memcpy(data,rx_buffers[slot],length);
    rx_ring[slot].status=0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    rx_slot=(slot+1)%RX_SLOTS;
    wr(0x2818,slot);
    return length;
}
