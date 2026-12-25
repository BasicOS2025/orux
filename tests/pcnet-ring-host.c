/* SPDX-License-Identifier: GPL-2.0-only */
/* Host PCI/I/O substitute for the actual ring and error-path driver code. */
#include <assert.h>
#include <stdio.h>
#include "../src/os.h"
enum { MOCK_PORT=0x1000 };
static uint16_t mock_csr[128],mock_bcr[128],rap;
static uint32_t cmdreg;
static bool bad_style,bad_init;
static uint8_t mock_inb(uint16_t port){
    static const uint8_t mac[6]={0x02,0x10,0x22,0x33,0x44,0x55};
    assert(port>=MOCK_PORT&&port<MOCK_PORT+6);return mac[port-MOCK_PORT];
}
static uint16_t mock_inw(uint16_t port){
    if(port==MOCK_PORT+0x14){mock_csr[0]=4;rap=0;return 0;}
    if(port==MOCK_PORT+0x10)return mock_csr[rap];
    if(port==MOCK_PORT+0x16)return mock_bcr[rap];
    assert(0);return 0;
}
static void mock_outw(uint16_t port,uint16_t value){
    if(port==MOCK_PORT+0x12){rap=value;assert(rap<128);return;}
    if(port==MOCK_PORT+0x16){mock_bcr[rap]=bad_style?0:value;return;}
    assert(port==MOCK_PORT+0x10);
    if(rap){mock_csr[rap]=value;return;}
    if(value&4){mock_csr[0]=4;return;}
    if(value&1){mock_csr[0]=bad_init?0x0800:0x0101;return;}
    if(value&2){mock_csr[0]=0x0032;return;}
    mock_csr[0]&=~(value&0x7f00);
}
#define inb mock_inb
#define inw mock_inw
#define outw mock_outw
#include "../src/pcnet.c"
#undef inb
#undef inw
#undef outw
uint32_t pci_find(uint16_t vendor,uint16_t device){assert(vendor==0x1022&&device==0x2000);return 1;}
uint32_t pci_read(uint32_t dev,unsigned reg){assert(dev==1);return reg==0x10?MOCK_PORT|1:reg==4?cmdreg:0;}
void pci_write(uint32_t dev,unsigned reg,uint32_t value){assert(dev==1&&reg==4);cmdreg=value;}
void print(const char *s){(void)s;}
int main(void){
    uint8_t mac[6],out[PCNET_BUFFER],frame[64];memset(frame,0x5a,sizeof(frame));
    bad_style=true;assert(!pcnet_init(mac)&&cmdreg==0&&!ready);
    bad_style=false;bad_init=true;assert(!pcnet_init(mac)&&cmdreg==0&&!ready);
    bad_init=false;assert(pcnet_init(mac)&&ready&&cmdreg==5&&mock_bcr[20]==2);
    assert(config.rx_length==0x60&&config.tx_length==0x30&&config.mac[0]==2);
    assert(config.rx_address==(uint32_t)(uintptr_t)rx_ring&&config.tx_address==(uint32_t)(uintptr_t)tx_ring);
    assert(sizeof(config)==28&&sizeof(rx_ring)==1024&&sizeof(tx_ring)==128);
    assert(pcnet_receive(out,sizeof(out))==0&&rx_slot==0);
    for(unsigned cycle=0;cycle<3;cycle++){
        for(unsigned i=0;i<PCNET_RX_SLOTS;i++){
            unsigned slot=(rx_slot+i)%PCNET_RX_SLOTS;
            assert(rx_ring[slot].status==PCNET_OWN&&rx_ring[slot].byte_count==0xf800);
            rx_ring[slot].message=1518;
            rx_ring[slot].status=PCNET_STP|PCNET_ENP;
            memset(rx_buffers[slot],(int)(cycle+i),1514);
        }
        for(unsigned i=0;i<PCNET_RX_SLOTS;i++){
            unsigned slot=rx_slot;
            assert(pcnet_receive(out,sizeof(out))==1514);
            for(unsigned j=0;j<1514;j++)assert(out[j]==(uint8_t)(cycle+i));
            assert(rx_ring[slot].status==PCNET_OWN&&!rx_ring[slot].message);
        }
        assert(pcnet_receive(out,sizeof(out))==0);
    }
    /* Bad descriptor followed by good must not block the ring. */
    unsigned slot=rx_slot,good=(slot+1)%PCNET_RX_SLOTS;
    rx_ring[slot].status=PCNET_ERR|PCNET_STP|PCNET_ENP;rx_ring[slot].message=64;
    rx_ring[good].status=PCNET_STP|PCNET_ENP;rx_ring[good].message=64;
    memset(rx_buffers[good],0x33,60);
    assert(pcnet_receive(out,sizeof(out))==60&&out[0]==0x33);
    assert(rx_ring[slot].status==PCNET_OWN&&rx_ring[good].status==PCNET_OWN);
    for(unsigned i=0;i<4;i++){
        slot=rx_slot;rx_ring[slot].status=i==0?PCNET_STP:PCNET_STP|PCNET_ENP;
        rx_ring[slot].message=i==1?3:i==2?1600:100;
        assert(pcnet_receive(out,i==3?10:sizeof(out))==0);
        assert(rx_ring[slot].status==PCNET_OWN);
    }
    for(unsigned i=0;i<3*PCNET_TX_SLOTS;i++){
        slot=tx_slot;tx_ring[slot].status=0;
        pcnet_send(frame,48);
        assert(tx_ring[slot].status==(PCNET_OWN|PCNET_STP|PCNET_ENP));
        assert(tx_ring[slot].byte_count==(uint16_t)(0u-60));
        for(unsigned j=0;j<48;j++)assert(tx_buffers[slot][j]==0x5a);
        for(unsigned j=48;j<60;j++)assert(tx_buffers[slot][j]==0);
    }
    slot=tx_slot;pcnet_send(frame,1515);assert(tx_slot==slot);
    puts("PCNET_RX64_TX8_WRAP_REARM_AND_PADDING_OK (host I/O substitute)");return 0;
}
