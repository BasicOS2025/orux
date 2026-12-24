/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/tcp-tx.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    struct tcp_tx_state t={.base=UINT32_MAX-255,.used=4096,.window=4096,.retries=2,.due_ms=123};
    unsigned n=0;
    assert(tcp_tx_room(&t)==0);
    assert(!tcp_tx_ack(&t,t.base-1,4096,&n)&&t.used==4096);
    assert(!tcp_tx_ack(&t,t.base+4097,4096,&n)&&t.used==4096);
    assert(tcp_tx_ack(&t,t.base+512,4096,&n)&&n==512&&t.used==3584&&t.base==256);
    assert(t.write_epoch==1&&tcp_tx_room(&t)==512&&t.retries==0&&t.due_ms==0);
    assert(tcp_tx_ack(&t,t.base,0,&n)&&n==0&&tcp_tx_room(&t)==0);
    assert(tcp_tx_ack(&t,t.base,4096,&n)&&t.write_epoch==2&&tcp_tx_room(&t)==512);
    assert(tcp_tx_ack(&t,t.base+3584,4096,&n)&&n==3584&&t.used==0&&tcp_tx_room(&t)==4096);
    assert(tcp_tx_rto(0)==1000&&tcp_tx_rto(1)==2000&&tcp_tx_rto(6)==8000);
    puts("TCP_TX_ACK_WINDOW_WRAP_RTO_OK");
    return 0;
}
