/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_TCP_TX_H
#define BASICOS_TCP_TX_H
#include <stdint.h>
#include <stdbool.h>
enum { TCP_TX_CAP=4096, TCP_TX_SEGMENT=512, TCP_TX_RETRY_MAX=6 };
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
