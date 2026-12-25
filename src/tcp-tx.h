/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_TCP_TX_H
#define BASICOS_TCP_TX_H
#include <stdint.h>
#include <stdbool.h>
enum { TCP_TX_CAP=8192, TCP_TX_SEGMENT=1460, TCP_TX_DEFAULT_MSS=536, TCP_TX_RETRY_MAX=6 };
/* The remote MSS is an actual SYN option, capped to Ethernet IPv4 MTU.
   Missing or malformed options take the IPv4 default, never assume 1460. */
static inline unsigned tcp_tx_peer_mss(const uint8_t *opts,unsigned len){
    for(unsigned i=0;i<len;){
        unsigned kind=opts[i++];
        if(!kind)break;
        if(kind==1)continue;
        if(i>=len)return TCP_TX_DEFAULT_MSS;
        unsigned n=opts[i++];
        if(n<2||n-2>len-i)return TCP_TX_DEFAULT_MSS;
        if(kind==2){
            if(n!=4)return TCP_TX_DEFAULT_MSS;
            unsigned mss=((unsigned)opts[i]<<8)|opts[i+1];
            return mss?(mss<TCP_TX_SEGMENT?mss:TCP_TX_SEGMENT):TCP_TX_DEFAULT_MSS;
        }
        i+=n-2;
    }
    return TCP_TX_DEFAULT_MSS;
}
struct tcp_tx_state {
    uint32_t base;
    uint16_t used,window,write_epoch;
    uint8_t retries;
    uint64_t due_ms;
};
static inline unsigned tcp_tx_room(const struct tcp_tx_state *t){
    unsigned cap=t->window<TCP_TX_CAP?t->window:TCP_TX_CAP;
    return t->used<cap?cap-t->used:0;
}
/* A cumulative ACK can advance only within bytes actually sent. This
   unsigned delta also handles a sequence wrap at UINT32_MAX. */
static inline bool tcp_tx_ack(struct tcp_tx_state *t,uint32_t ack,uint16_t window,
                              unsigned *consumed){
    uint32_t delta=ack-t->base;
    if(delta>t->used)return false;
    unsigned before=tcp_tx_room(t);
    t->base=ack;t->used-=(uint16_t)delta;t->window=window;
    if(delta){t->retries=0;t->due_ms=0;}
    if(!before&&tcp_tx_room(t))++t->write_epoch;
    *consumed=(unsigned)delta;
    return true;
}
static inline uint64_t tcp_tx_rto(unsigned retries){
    return UINT64_C(1000)<<(retries>3?3:retries);
}
#endif
