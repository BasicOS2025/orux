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
    const uint8_t normal[]={1,2,4,5,180,0},small[]={2,4,2,0},large[]={2,4,255,255};
    const uint8_t malformed[]={2,5,1,2},missing[]={1,0},zero[]={2,4,0,0};
    assert(tcp_tx_peer_mss(normal,sizeof normal)==1460);
    assert(tcp_tx_peer_mss(small,sizeof small)==512);
    assert(tcp_tx_peer_mss(large,sizeof large)==TCP_TX_SEGMENT);
    assert(tcp_tx_peer_mss(malformed,sizeof malformed)==TCP_TX_DEFAULT_MSS);
    assert(tcp_tx_peer_mss(missing,sizeof missing)==TCP_TX_DEFAULT_MSS);
    assert(tcp_tx_peer_mss(zero,sizeof zero)==TCP_TX_DEFAULT_MSS);
    t.used=8192;t.window=16384;assert(tcp_tx_room(&t)==0);
    assert(tcp_tx_ack(&t,t.base+1460,16384,&n)&&n==1460&&tcp_tx_room(&t)==1460);
    struct tcp_keep_state k={0};
    assert(tcp_keep_idle(&k)==7200&&tcp_keep_interval(&k)==75&&tcp_keep_count(&k)==9);
    assert(tcp_keep_tick(&k,1000)==TCP_KEEP_NONE);
    k.enabled=true;k.idle=2;k.interval=1;k.count=3;
    assert(tcp_keep_tick(&k,1000)==TCP_KEEP_NONE&&k.due_ms==3000);
    assert(tcp_keep_tick(&k,2999)==TCP_KEEP_NONE);
    assert(tcp_keep_tick(&k,3000)==TCP_KEEP_PROBE&&k.probes==1);
    tcp_keep_activity(&k,3100);
    assert(k.probes==0&&k.due_ms==5100);
    assert(tcp_keep_tick(&k,5100)==TCP_KEEP_PROBE);
    assert(tcp_keep_tick(&k,6100)==TCP_KEEP_PROBE);
    assert(tcp_keep_tick(&k,7100)==TCP_KEEP_PROBE);
    assert(tcp_keep_tick(&k,8099)==TCP_KEEP_NONE);
    assert(tcp_keep_tick(&k,8100)==TCP_KEEP_TIMEOUT&&k.timed_out&&k.error_pending);
    assert(tcp_keep_tick(&k,9100)==TCP_KEEP_NONE);
    puts("TCP_KEEPALIVE_TIMER_OK");
    puts("TCP_TX_MSS_NEGOTIATION_OK");
    puts("TCP_TX_ACK_WINDOW_WRAP_RTO_OK");
    return 0;
}
