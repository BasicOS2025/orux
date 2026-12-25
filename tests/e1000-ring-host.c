/* SPDX-License-Identifier: GPL-2.0-only */
/* Host-only MMIO substitute; exercises real receive/transmit ring code, not hardware. */
#include <assert.h>
#include <stdio.h>
#include "../src/e1000.c"
static uint32_t mock_regs[0x6000/4];
uint32_t pci_find(uint16_t vendor,uint16_t device){(void)vendor;(void)device;return UINT32_MAX;}
uint32_t pci_read(uint32_t dev,unsigned reg){(void)dev;(void)reg;return 0;}
void pci_write(uint32_t dev,unsigned reg,uint32_t value){(void)dev;(void)reg;(void)value;}
void hardware_delay(unsigned ms){(void)ms;}
int main(void){
    registers=mock_regs;
    assert(RX_SLOTS==128&&TX_SLOTS==16);
    assert(sizeof(rx_ring)==2048&&sizeof(tx_ring)==256);
    assert((uintptr_t)rx_ring%128==0&&(uintptr_t)tx_ring%128==0);
    uint8_t out[BUFFER_SIZE];
    assert(e1000_receive(out,sizeof(out))==0&&rx_slot==0);
    for(unsigned cycle=0;cycle<3;++cycle){
        /* 127 filled hardware-owned descriptors, one unused slot. */
        for(unsigned i=0;i<RX_SLOTS-1;i++){
            unsigned slot=(rx_slot+i)%RX_SLOTS;
            assert(!rx_ring[slot].status);
            rx_ring[slot].length=1500; rx_ring[slot].status=3;
            memset(rx_buffers[slot],(int)(i+cycle),1500);
        }
        for(unsigned i=0;i<RX_SLOTS-1;i++){
            unsigned slot=rx_slot;
            assert(e1000_receive(out,sizeof(out))==1500);
            for(unsigned j=0;j<1500;j++)assert(out[j]==(uint8_t)(i+cycle));
            assert(!rx_ring[slot].status);
            assert(rd(0x2818)==slot&&rx_slot==(slot+1)%RX_SLOTS);
        }
        assert(e1000_receive(out,sizeof(out))==0);
    }
    unsigned slot=rx_slot; rx_ring[slot].status=3;rx_ring[slot].length=64;rx_ring[slot].errors=1;
    assert(e1000_receive(out,sizeof(out))==0&&!rx_ring[slot].status&&rx_slot==(slot+1)%RX_SLOTS);
    slot=rx_slot; rx_ring[slot].status=3;rx_ring[slot].length=1500;
    assert(e1000_receive(out,64)==0&&!rx_ring[slot].status&&rx_slot==(slot+1)%RX_SLOTS);
    uint8_t frame[64]={0x5a};
    settled=true;
    for(unsigned i=0;i<3*TX_SLOTS;i++){
        unsigned t=tx_slot;tx_ring[t].status=1;e1000_send(frame,sizeof(frame));
        assert(tx_ring[t].length==sizeof(frame)&&tx_ring[t].status==0);
        assert(tx_buffers[t][0]==0x5a&&rd(0x3818)==(t+1)%TX_SLOTS);
    }
    puts("E1000_RX128_TX16_WRAP_OK (host MMIO substitute)");
    return 0;
}
