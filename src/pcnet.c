/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

/* AMD PCnet-PCI/FAST III (Am79C970/973), software style 2, polled
 * 32-bit DMA descriptors. Register and layout definitions follow AMD's
 * Am79C973/975 data sheet (21510). Legacy PCI I/O BAR, no host driver or
 * IRQ dependency. Keep all DMA addresses below the 32-bit device limit. */
enum {
    PCNET_RDP=0x10, PCNET_RAP=0x12, PCNET_RESET=0x14, PCNET_BDP=0x16,
    PCNET_INIT=0x0001, PCNET_START=0x0002, PCNET_STOP=0x0004, PCNET_TDMD=0x0008,
    PCNET_TXON=0x0010, PCNET_RXON=0x0020, PCNET_IDON=0x0100,
    PCNET_TINT=0x0200, PCNET_RINT=0x0400, PCNET_MERR=0x0800, PCNET_MISS=0x1000,
    PCNET_OWN=0x8000, PCNET_ERR=0x4000, PCNET_STP=0x0200, PCNET_ENP=0x0100,
    PCNET_RX_LOG=6, PCNET_TX_LOG=3,
    PCNET_RX_SLOTS=1<<PCNET_RX_LOG, PCNET_TX_SLOTS=1<<PCNET_TX_LOG,
    PCNET_BUFFER=2048
};
struct pcnet_init_block {
    uint16_t mode;
    uint8_t rx_length,tx_length;
    uint8_t mac[6];
    uint16_t reserved;
    uint32_t filter[2];
    uint32_t rx_address,tx_address;
};
struct pcnet_desc {
    uint32_t address;
    uint16_t byte_count,status;
    uint32_t message,reserved;
};
_Static_assert(sizeof(struct pcnet_init_block)==28,"PCnet init block layout");
_Static_assert(sizeof(struct pcnet_desc)==16,"PCnet DMA descriptor layout");
static struct pcnet_init_block config __attribute__((aligned(16)));
static volatile struct pcnet_desc rx_ring[PCNET_RX_SLOTS] __attribute__((aligned(16)));
static volatile struct pcnet_desc tx_ring[PCNET_TX_SLOTS] __attribute__((aligned(16)));
static uint8_t rx_buffers[PCNET_RX_SLOTS][PCNET_BUFFER] __attribute__((aligned(16)));
static uint8_t tx_buffers[PCNET_TX_SLOTS][PCNET_BUFFER] __attribute__((aligned(16)));
static uint16_t pcnet_port;
static unsigned rx_slot,tx_slot;
static bool ready;

static uint16_t csr_read(unsigned reg){
    outw(pcnet_port+PCNET_RAP,(uint16_t)reg);
    return inw(pcnet_port+PCNET_RDP);
}
static void csr_write(unsigned reg,uint16_t value){
    outw(pcnet_port+PCNET_RAP,(uint16_t)reg);
    outw(pcnet_port+PCNET_RDP,value);
}
static uint16_t bcr_read(unsigned reg){
    outw(pcnet_port+PCNET_RAP,(uint16_t)reg);
    return inw(pcnet_port+PCNET_BDP);
}
static void bcr_write(unsigned reg,uint16_t value){
    outw(pcnet_port+PCNET_RAP,(uint16_t)reg);
    outw(pcnet_port+PCNET_BDP,value);
}
static bool dma32(const volatile void *ptr,size_t bytes){
#ifdef __x86_64__
    if((uintptr_t)ptr>UINT32_MAX)return false;
#endif
    return bytes&&bytes-1<=UINT32_MAX-(uint32_t)(uintptr_t)ptr;
}
static void rearm_rx(unsigned slot){
    rx_ring[slot].byte_count=(uint16_t)(0u-PCNET_BUFFER);
    rx_ring[slot].message=0;
    rx_ring[slot].reserved=0;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    rx_ring[slot].status=PCNET_OWN;
}
bool pcnet_init(uint8_t mac[6]){
    ready=false;
    uint32_t pci=pci_find(0x1022,0x2000);
    if(pci==UINT32_MAX)return false;
    uint32_t bar=pci_read(pci,0x10);
    if(!(bar&1)||(bar&~3u)>UINT16_MAX-0x17||!(bar&~3u))return false;
    if(!dma32(&config,sizeof(config))||!dma32(rx_ring,sizeof(rx_ring))||
       !dma32(tx_ring,sizeof(tx_ring))||!dma32(rx_buffers,sizeof(rx_buffers))||
       !dma32(tx_buffers,sizeof(tx_buffers)))return false;
    pcnet_port=(uint16_t)(bar&~3u);
    uint32_t command=pci_read(pci,4)&0xffffu;
    pci_write(pci,4,command|5u); /* PCI I/O and bus master enable */
    (void)inw(pcnet_port+PCNET_RESET);
    csr_write(0,PCNET_STOP);
    if((csr_read(0)&PCNET_STOP)==0)goto fail;
    bcr_write(20,2); /* SWSTYLE 2: full 32-bit addresses */
    if((bcr_read(20)&0xffu)!=2)goto fail;
    unsigned nonzero=0,not_ff=0;
    for(unsigned i=0;i<6;i++){
        mac[i]=inb(pcnet_port+i);
        nonzero|=mac[i];not_ff|=(unsigned)(mac[i]^255u);
    }
    if(!nonzero||!not_ff||(mac[0]&1))goto fail;
    memset(&config,0,sizeof(config));
    config.rx_length=PCNET_RX_LOG<<4;
    config.tx_length=PCNET_TX_LOG<<4;
    memcpy(config.mac,mac,6);
    config.rx_address=(uint32_t)(uintptr_t)rx_ring;
    config.tx_address=(uint32_t)(uintptr_t)tx_ring;
    rx_slot=tx_slot=0;
    for(unsigned i=0;i<PCNET_RX_SLOTS;i++){
        rx_ring[i].address=(uint32_t)(uintptr_t)rx_buffers[i];
        rearm_rx(i);
    }
    for(unsigned i=0;i<PCNET_TX_SLOTS;i++)
        tx_ring[i]=(struct pcnet_desc){.address=(uint32_t)(uintptr_t)tx_buffers[i]};
    uint32_t address=(uint32_t)(uintptr_t)&config;
    csr_write(1,(uint16_t)address);
    csr_write(2,(uint16_t)(address>>16));
    /* Leave receive FCS stripping off: MCNT includes four FCS bytes.
       Interrupt enable stays clear; all receive and transmit work is polled. */
    csr_write(4,(uint16_t)(csr_read(4)&~0x0800u));
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    csr_write(0,PCNET_INIT);
    for(unsigned i=0;i<200000;i++){
        uint16_t status=csr_read(0);
        if(status&PCNET_MERR)goto fail;
        if(status&PCNET_IDON){
            csr_write(0,PCNET_IDON|PCNET_START);
            uint16_t started=csr_read(0);
            if((started&(PCNET_RXON|PCNET_TXON))!=(PCNET_RXON|PCNET_TXON))goto fail;
            ready=true;
            print("PCnet 32-bit DMA ready\n");
            return true;
        }
    }
fail:
    csr_write(0,PCNET_STOP);
    pci_write(pci,4,command);
    return false;
}
void pcnet_send(const uint8_t *data,size_t length){
    if(!ready||!data||length<14||length>1514)return;
    unsigned slot=tx_slot;
    for(unsigned i=0;tx_ring[slot].status&PCNET_OWN;i++)
        if(i==100000)return;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    memcpy(tx_buffers[slot],data,length);
    if(length<60){memset(tx_buffers[slot]+length,0,60-length);length=60;}
    tx_ring[slot].byte_count=(uint16_t)(0u-length);
    tx_ring[slot].message=0;
    tx_ring[slot].reserved=0;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    tx_ring[slot].status=PCNET_OWN|PCNET_STP|PCNET_ENP;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    tx_slot=(slot+1)%PCNET_TX_SLOTS;
    csr_write(0,PCNET_TDMD|PCNET_TINT);
}
size_t pcnet_receive(uint8_t *data,size_t capacity){
    if(!ready||!data)return 0;
    for(unsigned scanned=0;scanned<PCNET_RX_SLOTS;scanned++){
        unsigned slot=rx_slot;
        uint16_t status=rx_ring[slot].status;
        if(status&PCNET_OWN)return 0;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        size_t count=rx_ring[slot].message&0xfffu;
        size_t length=0;
        if((status&(PCNET_ERR|PCNET_STP|PCNET_ENP))==(PCNET_STP|PCNET_ENP)&&
           count>=18&&count<=1518&&count<=PCNET_BUFFER&&count-4<=capacity){
            length=count-4;
            memcpy(data,rx_buffers[slot],length);
        }
        /* Drop malformed/chained/errored frames and always return the
           descriptor to the device; callers never see partial packets. */
        rearm_rx(slot);
        rx_slot=(slot+1)%PCNET_RX_SLOTS;
        csr_write(0,PCNET_RINT|PCNET_MISS);
        if(length)return length;
    }
    return 0;
}
