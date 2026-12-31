/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

/* Preserve QEMU user networking defaults if DHCP is unavailable. */
static uint32_t guest=0x0a00020fu,gateway=0x0a000202u,dns=0x0a000203u,netmask=0xffffff00u;
static bool has_lease,qemu_fallback;
#define RING_SIZE 8192
#define POLLS 2000u
static uint8_t rx[RING_SIZE+16+1536] __attribute__((aligned(16)));
static uint8_t tx[4][1536] __attribute__((aligned(16)));
static uint8_t mac[6], peer[6], frame[1536];
static uint16_t nic, rx_pos, next_id, local_port=49151;
static bool port_used(bool udp,uint16_t port);
static uint16_t native_source_port(bool udp){
    for(unsigned i=0;i<16384;i++){
        if(local_port<49151||local_port==65535)local_port=49151;
        if(!port_used(udp,++local_port))return local_port;
    }
    return 0;
}
static unsigned tx_pos;
enum ethernet_driver { NET_NONE, NET_RTL8139, NET_E1000, NET_PCNET };
static enum ethernet_driver adapter;
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0]<<8|p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p)<<16|be16(p+2); }
static void put16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)(v>>8); p[1]=(uint8_t)v; }
static void put32(uint8_t *p,uint32_t v) { put16(p,(uint16_t)(v>>16)); put16(p+2,(uint16_t)v); }
static uint16_t checksum(const uint8_t *p,size_t len,uint32_t sum) {
    while (len>=2) { sum+=be16(p); p+=2; len-=2; }
    if (len) sum+=(uint16_t)p[0]<<8;
    while (sum>>16) sum=(sum&0xffff)+(sum>>16);
    return (uint16_t)~sum;
}
static bool rtl_init(void) {
    uint32_t pci=pci_find(0x10ec,0x8139);
    if (pci==UINT32_MAX) return false;
    uint32_t bar=pci_read(pci,0x10);
    if (!(bar&1)||(bar&~3u)>UINT16_MAX-256) return false;
    nic=(uint16_t)(bar&~3u);
    pci_write(pci,4,(pci_read(pci,4)&0xffff)|5);
    outb(nic+0x52,0);
    outb(nic+0x37,0x10);
    for (unsigned trial=0;inb(nic+0x37)&0x10;++trial) if (trial==10000) return false;
    for (unsigned i=0;i<6;++i) mac[i]=inb(nic+i);
    outl(nic+0x30,(uint32_t)(uintptr_t)rx);
    outw(nic+0x3c,0);
    outb(nic+0x37,0x0c);
    outl(nic+0x44,0x8a);
    return true;
}
static void rtl_transmit(const uint8_t *data,size_t len) {
    unsigned slot=tx_pos++%4;
    if (len>sizeof(tx[slot])) return;
    for (unsigned i=0;!(inl(nic+0x10+4*slot)&0x2000);++i) if (i==10000) return;
    memcpy(tx[slot],data,len);
    if (len<60) { memset(tx[slot]+len,0,60-len); len=60; }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outl(nic+0x20+4*slot,(uint32_t)(uintptr_t)tx[slot]);
    outl(nic+0x10+4*slot,(uint32_t)len);
}
static size_t rtl_receive(void) {
    if (inb(nic+0x37)&1) return 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    uint16_t status=le16(rx+rx_pos), len=le16(rx+rx_pos+2);
    if (len==0xfff0) return 0;
    if (len<18||len>sizeof(frame)+4) {
        outb(nic+0x37,4); rx_pos=0; outw(nic+0x38,0xfff0);
        outb(nic+0x37,12); outl(nic+0x44,0x8a);
        return 0;
    }
    if (status&1) memcpy(frame,rx+rx_pos+4,len-4);
    rx_pos=(uint16_t)(((rx_pos+len+7)&~3u)%RING_SIZE);
    outw(nic+0x38,(uint16_t)(rx_pos-16));
    outw(nic+0x3e,0xffff);
    return status&1?len-4:0;
}
bool net_init(void) {
    if (rtl_init()) adapter=NET_RTL8139;
    else if (e1000_init(mac)) adapter=NET_E1000;
    else if (pcnet_init(mac)) adapter=NET_PCNET;
    qemu_fallback=pci_find(0x1234,0x1111)!=UINT32_MAX;
    return adapter!=NET_NONE;
}
const char *net_name(void) {
    if (adapter==NET_RTL8139) return "Realtek RTL8139";
    if (adapter==NET_E1000) return "Intel 82540EM (E1000)";
    if (adapter==NET_PCNET) return "AMD PCnet-PCI / FAST III";
    return tr("Ethernet aygıtı bulunamadı","No Ethernet adapter found");
}
static void transmit(const uint8_t *data,size_t length) {
    if (adapter==NET_E1000) e1000_send(data,length);
    else if (adapter==NET_RTL8139) rtl_transmit(data,length);
    else if (adapter==NET_PCNET) pcnet_send(data,length);
}
/* A readiness probe must not sleep for every idle descriptor. The
   synchronous DHCP/DNS/connect loops still use their timed receive. */
static size_t receive_mode(bool wait_idle) {
    static bool scheduled;
    if (!scheduled) { scheduled=true; outb(0x21,(uint8_t)(inb(0x21)&~(1u<<0))); }
    size_t length=adapter==NET_E1000?e1000_receive(frame,sizeof(frame)):
        adapter==NET_PCNET?pcnet_receive(frame,sizeof(frame)):
        adapter==NET_RTL8139?rtl_receive():0;
    if (!length&&wait_idle) hardware_delay(1);
    return length;
}
static size_t receive(void){return receive_mode(true);}
static void ethernet(uint8_t *p,const uint8_t *dest,uint16_t protocol) {
    memcpy(p,dest,6); memcpy(p+6,mac,6); put16(p+12,protocol);
}
enum { DHCP_PORT_CLIENT=68, DHCP_PORT_SERVER=67 };
struct offer { uint32_t address, server, mask, router, resolver; uint8_t type; };

static unsigned dhcp_option(uint8_t *out,unsigned tag,uint32_t value) {
    out[0]=(uint8_t)tag; out[1]=4; put32(out+2,value);
    return 6;
}
static void dhcp_send(uint32_t xid,const struct offer *offer) {
    static const uint8_t broadcast[6]={255,255,255,255,255,255};
    uint8_t packet[342]={0};
    uint8_t *ip=packet+14, *udp=ip+20, *dhcp=udp+8;
    ethernet(packet,broadcast,0x0800);
    dhcp[0]=1; dhcp[1]=1; dhcp[2]=6;
    put32(dhcp+4,xid); put16(dhcp+10,0x8000); memcpy(dhcp+28,mac,6);
    put32(dhcp+236,0x63825363);
    unsigned used=240;
    dhcp[used++]=53; dhcp[used++]=1; dhcp[used++]=offer?3:1;
    if (offer) {
        used+=dhcp_option(dhcp+used,50,offer->address);
        used+=dhcp_option(dhcp+used,54,offer->server);
    }
    dhcp[used++]=55; dhcp[used++]=3; dhcp[used++]=1; dhcp[used++]=3; dhcp[used++]=6;
    dhcp[used]=255;
    /* The BOOTP minimum is 300 octets, including options and padding. */
    put16(udp,DHCP_PORT_CLIENT); put16(udp+2,DHCP_PORT_SERVER); put16(udp+4,308);
    ip[0]=0x45; ip[8]=64; ip[9]=17;
    put16(ip+2,328); put16(ip+4,++next_id); put32(ip+16,UINT32_MAX);
    put16(ip+10,checksum(ip,20,0));
    transmit(packet,sizeof(packet));
}
static bool dhcp_read(uint32_t xid,struct offer *offer) {
    size_t available=receive();
    if (available<14+20+8+240||be16(frame+12)!=0x0800) return false;
    const uint8_t *ip=frame+14;
    unsigned ihl=(ip[0]&15)*4u,total=be16(ip+2);
    if ((ip[0]>>4)!=4||ihl<20||total<ihl+248||total>available-14||
        ip[9]!=17||(be16(ip+6)&0x3fff)) return false;
    const uint8_t *udp=ip+ihl;
    unsigned len=be16(udp+4);
    if (be16(udp)!=DHCP_PORT_SERVER||be16(udp+2)!=DHCP_PORT_CLIENT||len>total-ihl||len<248)
        return false;
    const uint8_t *dhcp=udp+8;
    len-=8;
    if (dhcp[0]!=2||dhcp[1]!=1||dhcp[2]!=6||be32(dhcp+4)!=xid||
        memcmp(dhcp+28,mac,6)||be32(dhcp+236)!=0x63825363) return false;
    struct offer result={.address=be32(dhcp+16)};
    for (unsigned i=240;i<len;) {
        unsigned option=dhcp[i++];
        if (option==255) break;
        if (!option) continue;
        if (i>=len) return false;
        unsigned count=dhcp[i++];
        if (count>len-i) return false;
        if (option==53&&count==1) result.type=dhcp[i];
        if (count>=4) {
            if (option==1) result.mask=be32(dhcp+i);
            if (option==3) result.router=be32(dhcp+i);
            if (option==6) result.resolver=be32(dhcp+i);
            if (option==54) result.server=be32(dhcp+i);
        }
        i+=count;
    }
    if (!result.type||!result.address||result.address==UINT32_MAX) return false;
    *offer=result;
    return true;
}
bool net_dhcp(void) {
    if (adapter==NET_NONE) return false;
    uint32_t xid=0x42534f53^be32(mac+2)^++next_id;
    struct offer offer;
    bool found=false;
    for (unsigned attempt=0;attempt<3&&!found;++attempt) {
        dhcp_send(xid,NULL);
        for (unsigned i=0;i<POLLS;++i)
            if (dhcp_read(xid,&offer)&&offer.type==2&&offer.server) { found=true; break; }
    }
    if (!found) return false;
    for (unsigned attempt=0;attempt<3;++attempt) {
        dhcp_send(xid,&offer);
        for (unsigned i=0;i<POLLS;++i) {
            struct offer ack;
            if (!dhcp_read(xid,&ack)||ack.type!=5||ack.address!=offer.address||
                (ack.server&&ack.server!=offer.server)) continue;
            guest=ack.address; gateway=ack.router?ack.router:offer.router;
            dns=ack.resolver?ack.resolver:offer.resolver;
            netmask=ack.mask?ack.mask:offer.mask?offer.mask:0xffffff00u;
            has_lease=true;
            return true;
        }
    }
    return false;
}
void net_configure(void) {
    if (!network_disabled()&&!has_lease) (void)net_dhcp();
}
const char *net_resolver_address(void){
    static char address[16];
    if(network_disabled()||adapter==NET_NONE||(!has_lease&&!qemu_fallback)||!dns)return "";
    char *out=address;
    for(int bit=24;bit>=0;bit-=8){
        unsigned value=(dns>>bit)&255;
        if(value>=100)*out++=(char)('0'+value/100);
        if(value>=10)*out++=(char)('0'+(value/10)%10);
        *out++=(char)('0'+value%10);
        if(bit)*out++='.';
    }
    *out=0;return address;
}
const char *net_address(bool lease_only) {
    static char address[16];
    if (network_disabled()||adapter==NET_NONE||(!has_lease&&(lease_only||!qemu_fallback))) return NULL;
    char *out=address;
    for (int bit=24;bit>=0;bit-=8) {
        unsigned value=(guest>>bit)&255;
        if (value>=100) *out++=(char)('0'+value/100);
        if (value>=10) *out++=(char)('0'+(value/10)%10);
        *out++=(char)('0'+value%10);
        if (bit) *out++='.';
    }
    *out=0;
    return address;
}
static void nl_put16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); }
static void nl_put32(uint8_t *p,uint32_t v) {
    nl_put16(p,(uint16_t)v); nl_put16(p+2,(uint16_t)(v>>16));
}
static size_t nl_attribute(uint8_t *out,size_t at,uint16_t type,const void *value,size_t len) {
    size_t raw=len+4,aligned=(raw+3)&~(size_t)3;
    nl_put16(out+at,(uint16_t)raw); nl_put16(out+at+2,type);
    memcpy(out+at+4,value,len);
    if (aligned>raw) memset(out+at+raw,0,aligned-raw);
    return at+aligned;
}
static void nl_message(uint8_t *out,uint16_t type,uint16_t flags,uint32_t seq,uint32_t len) {
    nl_put32(out,len); nl_put16(out+4,type); nl_put16(out+6,flags);
    nl_put32(out+8,seq); nl_put32(out+12,0);
}
static size_t nl_done(uint8_t *out,size_t at,uint32_t seq,size_t cap) {
    if (at+20>cap) return 0;
    nl_message(out+at,3,2,seq,20); nl_put32(out+at+16,0);
    return at+20;
}
size_t netlink_route_snapshot(const uint8_t *request,size_t length,uint8_t *out,size_t cap) {
    if (!request||!out||length<16||cap<20) return 0;
    net_configure();
    uint16_t type=(uint16_t)request[4]|(uint16_t)request[5]<<8;
    uint32_t seq=(uint32_t)request[8]|(uint32_t)request[9]<<8|
        (uint32_t)request[10]<<16|(uint32_t)request[11]<<24;
    size_t at=0;
    if (!net_address(false)) return nl_done(out,0,seq,cap);
    if (type==18&&cap>=64) { /* RTM_GETLINK -> RTM_NEWLINK */
        at=32;
        memset(out,0,at);
        out[16]=0; nl_put16(out+18,1); nl_put32(out+20,2);
        nl_put32(out+24,0x1043); nl_put32(out+28,UINT32_MAX);
        at=nl_attribute(out,at,1,mac,6);
        static const char name[]="eth0";
        at=nl_attribute(out,at,3,name,sizeof(name));
        uint8_t mtu[4]={0xdc,0x05,0,0},state=6;
        at=nl_attribute(out,at,4,mtu,sizeof(mtu));
        at=nl_attribute(out,at,16,&state,1);
        nl_message(out,16,2,seq,(uint32_t)at);
    } else if (type==22&&guest&&cap>=72) { /* RTM_GETADDR -> RTM_NEWADDR */
        at=24;
        memset(out,0,at);
        out[16]=2;
        uint32_t mask=netmask; unsigned prefix=0;
        while (mask&0x80000000u) { ++prefix; mask<<=1; }
        out[17]=(uint8_t)prefix; nl_put32(out+20,2);
        uint8_t ip[4],broadcast[4]; put32(ip,guest); put32(broadcast,guest|~netmask);
        at=nl_attribute(out,at,1,ip,4);
        at=nl_attribute(out,at,2,ip,4);
        static const char name[]="eth0";
        at=nl_attribute(out,at,3,name,sizeof(name));
        at=nl_attribute(out,at,4,broadcast,4);
        nl_message(out,20,2,seq,(uint32_t)at);
    } else if (type==26&&gateway&&cap>=64) { /* RTM_GETROUTE -> RTM_NEWROUTE */
        at=28;
        memset(out,0,at);
        out[16]=2;   /* AF_INET */
        out[20]=254; /* main table */
        out[21]=has_lease?16:4; /* DHCP or static */
        out[23]=1;   /* unicast */
        uint8_t hop[4],index[4];
        put32(hop,gateway);
        nl_put32(index,2);
        at=nl_attribute(out,at,5,hop,4);
        at=nl_attribute(out,at,4,index,4);
        nl_message(out,24,2,seq,(uint32_t)at);
    }
    return nl_done(out,at,seq,cap);
}
static void arp_packet(uint8_t *p,const uint8_t *dest,uint16_t op,uint32_t target_ip) {
    ethernet(p,dest,0x0806);
    put16(p+14,1); put16(p+16,0x0800); p[18]=6; p[19]=4;
    put16(p+20,op);
    memcpy(p+22,mac,6); put32(p+28,guest);
    if (op==1) memset(p+32,0,6); else memcpy(p+32,dest,6);
    put32(p+38,target_ip);
}
static void arp_reply(size_t len) {
    if (len>=42&&be16(frame+12)==0x0806&&be16(frame+20)==1&&be32(frame+38)==guest) {
        uint8_t p[42];
        arp_packet(p,frame+22,2,be32(frame+28));
        transmit(p,sizeof(p));
    }
}
/* Transport packets can arrive while ARP is resolving another socket.
   Keep them for their real recipient rather than discarding them. */
static void queue_inbound_frame(size_t got);
static bool arp(uint32_t addr) {
    uint8_t p[42], broadcast[6]={255,255,255,255,255,255};
    arp_packet(p,broadcast,1,addr);
    for (unsigned attempt=0;attempt<3;++attempt) {
        transmit(p,sizeof(p));
        for (unsigned i=0;i<POLLS;++i) {
            size_t len=receive();
            if (len>=42&&be16(frame+12)==0x0806&&be16(frame+20)==2&&
                be32(frame+28)==addr&&be32(frame+38)==guest) {
                memcpy(peer,frame+22,6);
                return true;
            }
            queue_inbound_frame(len);
            arp_reply(len);
        }
    }
    return false;
}
static void ip_header(uint8_t *p,uint32_t dest,uint8_t proto,uint16_t len) {
    ethernet(p,peer,0x0800);
    uint8_t *ip=p+14;
    memset(ip,0,20);
    ip[0]=0x45; ip[8]=64; ip[9]=proto;
    put16(ip+2,len+20); put16(ip+4,++next_id); put16(ip+6,0x4000);
    put32(ip+12,guest); put32(ip+16,dest);
    put16(ip+10,checksum(ip,20,0));
}
/* A bounded FIFO demultiplexes real received IPv4 transport packets.
   A readiness probe for one socket must never consume another's reply. */
enum { INET_BACKLOG=64, INET_PACKET_MAX=1500 };
struct pending_ip {
    uint64_t order;
    uint32_t source;
    uint16_t source_port,dest_port,size;
    uint8_t protocol,data[INET_PACKET_MAX];
};
static struct pending_ip inbound[INET_BACKLOG];
static uint64_t inbound_serial;
static uint8_t inbound_result[INET_PACKET_MAX];
static const uint8_t *parse_ip_frame(size_t got,uint32_t *source,uint8_t *proto,size_t *length){
    if(got<34||be16(frame+12)!=0x0800)return NULL;
    const uint8_t *ip=frame+14;
    unsigned ihl=(ip[0]&15)*4u,total=be16(ip+2);
    if((ip[0]>>4)!=4||ihl<20||ihl>total||total>got-14||
       (be16(ip+6)&0x3fff)||be32(ip+16)!=guest)return NULL;
    *source=be32(ip+12);*proto=ip[9];*length=total-ihl;
    return ip+ihl;
}
static void queue_transport(uint32_t source,uint8_t proto,const uint8_t *data,size_t size){
    if((proto!=6&&proto!=17)||size<4||size>INET_PACKET_MAX||
       !port_used(proto==17,be16(data+2)))return;
    unsigned slot=0;
    for(unsigned i=0;i<INET_BACKLOG;i++){
        if(!inbound[i].order){slot=i;break;}
        if(inbound[i].order<inbound[slot].order)slot=i;
    }
    struct pending_ip *p=&inbound[slot];
    p->order=++inbound_serial;p->source=source;p->protocol=proto;
    p->source_port=be16(data);p->dest_port=be16(data+2);p->size=(uint16_t)size;
    memcpy(p->data,data,size);
}
static void queue_inbound_frame(size_t got){
    uint32_t source;uint8_t proto;size_t length;
    const uint8_t *data=parse_ip_frame(got,&source,&proto,&length);
    if(data)queue_transport(source,proto,data,length);
}
static void purge_transport(uint8_t proto,uint16_t local){
    if(local)for(unsigned i=0;i<INET_BACKLOG;i++)
        if(inbound[i].order&&inbound[i].protocol==proto&&inbound[i].dest_port==local)inbound[i].order=0;
}
static const uint8_t *ip_receive_port_mode(uint32_t source,uint8_t proto,uint16_t sport,uint16_t dport,
                                          size_t *length,uint32_t *actual_source,bool wait_idle){
    unsigned chosen=INET_BACKLOG;
    for(unsigned i=0;i<INET_BACKLOG;i++){
        struct pending_ip *p=&inbound[i];
        if(!p->order||p->protocol!=proto||(source&&p->source!=source)||
           (sport&&p->source_port!=sport)||(dport&&p->dest_port!=dport))continue;
        if(chosen==INET_BACKLOG||p->order<inbound[chosen].order)chosen=i;
    }
    if(chosen<INET_BACKLOG){
        struct pending_ip *p=&inbound[chosen];
        *length=p->size;if(actual_source)*actual_source=p->source;
        memcpy(inbound_result,p->data,p->size);p->order=0;
        return inbound_result;
    }
    size_t got=receive_mode(wait_idle);arp_reply(got);
    uint32_t from;uint8_t protocol;size_t size;
    const uint8_t *data=parse_ip_frame(got,&from,&protocol,&size);
    if(!data)return NULL;
    if(protocol==proto&&(!source||source==from)&&
       ((!sport&&!dport)||(size>=4&&(!sport||sport==be16(data))&&(!dport||dport==be16(data+2))))){
        *length=size;if(actual_source)*actual_source=from;
        return data;
    }
    queue_transport(from,protocol,data,size);
    return NULL;
}
static const uint8_t *ip_receive_port(uint32_t source,uint8_t proto,uint16_t sport,uint16_t dport,
                                     size_t *length,uint32_t *actual_source){
    return ip_receive_port_mode(source,proto,sport,dport,length,actual_source,true);
}
static const uint8_t *ip_receive(uint32_t source,uint8_t proto,size_t *length){
    return ip_receive_port(source,proto,0,0,length,NULL);
}
static uint32_t dotted(const char *host) {
    uint32_t ip=0;
    for (unsigned i=0;i<4;++i) {
        unsigned n=0, digits=0;
        while (*host>='0'&&*host<='9'&&digits<3) { n=10*n+(*host++-'0'); ++digits; }
        if (!digits||n>255||*host!=(i==3?0:'.')) return 0;
        ip=ip<<8|n;
        ++host;
    }
    return ip;
}
static bool dns_skip(const uint8_t *dns,size_t len,size_t *off) {
    while (*off<len) {
        unsigned n=dns[(*off)++];
        if (!n) return true;
        if ((n&0xc0)==0xc0) return (*off)++<len;
        if (n>63||n>len-*off) return false;
        *off+=n;
    }
    return false;
}
static uint32_t resolve(const char *host) {
    uint32_t numeric=dotted(host);
    if (numeric) return numeric;
    if (!dns||!arp((dns&netmask)==(guest&netmask)?dns:gateway)) return 0;
    uint8_t request[512]={0};
    uint8_t *udp=request+34, *query=udp+8;
    const uint16_t id=++next_id;
    uint16_t source=native_source_port(true);if(!source)return 0;
    put16(query,id); put16(query+2,0x0100); put16(query+4,1);
    size_t n=12;
    const char *start=host;
    for (const char *p=host;;++p) if (*p=='.'||!*p) {
        size_t label=(size_t)(p-start);
        if (!label||label>63||n+label+6>sizeof(request)-42) return 0;
        query[n++]=(uint8_t)label;
        memcpy(query+n,start,label); n+=label;
        if (!*p) break;
        start=p+1;
    }
    query[n++]=0; put16(query+n,1); put16(query+n+2,1); n+=4;
    put16(udp,source); put16(udp+2,53); put16(udp+4,(uint16_t)(n+8));
    ip_header(request,dns,17,(uint16_t)(n+8));
    for (unsigned attempt=0;attempt<2;++attempt) {
        transmit(request,42+n);
        for (unsigned i=0;i<POLLS;++i) {
            size_t received;
            const uint8_t *reply=ip_receive_port(dns,17,53,source,&received,NULL);
            if (!reply||received<20||be16(reply)!=53||be16(reply+2)!=source) continue;
            size_t payload=be16(reply+4);
            if (payload<20||payload>received) continue;
            reply+=8; payload-=8;
            if (be16(reply)!=id||!(reply[2]&0x80)||be16(reply+4)!=1) continue;
            if (reply[3]&15) return 0;
            size_t off=12;
            if (!dns_skip(reply,payload,&off)||off+4>payload) return 0;
            off+=4;
            for (unsigned j=0;j<be16(reply+6);++j) {
                if (!dns_skip(reply,payload,&off)||off+10>payload) return 0;
                unsigned type=be16(reply+off), klass=be16(reply+off+2), rdlen=be16(reply+off+8);
                off+=10;
                if (rdlen>payload-off) return 0;
                if (type==1&&klass==1&&rdlen==4) return be32(reply+off);
                off+=rdlen;
            }
            return 0;
        }
    }
    return 0;
}
bool net_ping(const char *host) {
    if (network_disabled()||adapter==NET_NONE) {
        print(tr("Ağ kullanılamıyor.\n","Networking is unavailable.\n")); return false;
    }
    net_configure();
    if (!net_address(false)) {
        print(tr("DHCP ile IPv4 adresi alınamadı.\n","Could not obtain an IPv4 address via DHCP.\n"));
        return false;
    }
    uint32_t dest=resolve(host);
    if (!dest) { print(tr("Adres çözümlenemedi.\n","Could not resolve the address.\n")); return false; }
    uint32_t next_hop=(dest&netmask)==(guest&netmask)?dest:gateway;
    if (!next_hop||!arp(next_hop)) {
        print(tr("Ağ geçidine veya hedefe ulaşılamadı.\n","Unable to reach the destination or gateway.\n"));
        return false;
    }
    unsigned replies=0;
    uint16_t id=++next_id;
    uint8_t packet[14+20+16], data[16]={8,0};
    put16(data+4,id); memcpy(data+8,"BasicOS",7);
    for (unsigned seq=1;seq<=3;++seq) {
        put16(data+6,(uint16_t)seq); put16(data+2,0);
        put16(data+2,checksum(data,sizeof(data),0));
        ip_header(packet,dest,1,sizeof(data));
        memcpy(packet+34,data,sizeof(data));
        transmit(packet,sizeof(packet));
        bool reply=false;
        for (unsigned i=0;i<POLLS*2;++i) {
            size_t len;
            const uint8_t *body=ip_receive(dest,1,&len);
            if (body&&len==sizeof(data)&&!body[0]&&!body[1]&&be16(body+4)==id&&
                be16(body+6)==seq&&!memcmp(body+8,data+8,8)&&!checksum(body,len,0)) {
                reply=true;
                break;
            }
        }
        if (reply) {
            ++replies; print(tr("Yanıt: ","Reply from ")); print(host); print(" seq=");
            number(seq); print("\n");
        } else print(tr("Yanıt gelmedi.\n","Request timed out.\n"));
    }
    number(replies); print(tr("/3 yanıt.\n","/3 replies.\n"));
    return replies!=0;
}
static void tcp_send(struct tcp *c,uint8_t flags,const char *payload,size_t len) {
    uint8_t p[1514], *t=p+34;
    unsigned header=(flags&2)?24:20;
    if (len>sizeof(p)-34-header) return;
    ip_header(p,c->dest,6,(uint16_t)(header+len));
    memset(t,0,header);
    put16(t,c->src_port); put16(t+2,c->dst_port); put32(t+4,c->seq);
    put32(t+8,c->ack); t[12]=(uint8_t)(header<<2); t[13]=flags;
    put16(t+14,c->dynamic_window?c->rx_window:4096);
    if (flags&2) { t[20]=2; t[21]=4; put16(t+22,TCP_TX_SEGMENT); }
    if (len) memcpy(t+header,payload,len);
    uint32_t pseudo=(guest>>16)+(guest&65535)+(c->dest>>16)+(c->dest&65535)+6+(uint32_t)(header+len);
    put16(t+16,checksum(t,header+len,pseudo));
    transmit(p,34+header+len);
}
static const uint8_t *tcp_receive_mode(struct tcp *c,size_t *total,unsigned *header,bool wait_idle) {
    const uint8_t *p=ip_receive_port_mode(c->dest,6,c->dst_port,c->src_port,total,NULL,wait_idle);
    if (!p||*total<20||be16(p)!=c->dst_port||be16(p+2)!=c->src_port) return NULL;
    *header=(p[12]>>4)*4u;
    if (*header<20||*header>*total) return NULL;
    return p;
}
static const uint8_t *tcp_receive(struct tcp *c,size_t *total,unsigned *header){
    return tcp_receive_mode(c,total,header,true);
}
static bool connect_tcp(struct tcp *c,uint16_t *window) {
    for (unsigned attempt=0;attempt<3;++attempt) {
        tcp_send(c,2,NULL,0);
        for (unsigned i=0;i<POLLS;++i) {
            size_t total; unsigned header;
            const uint8_t *t=tcp_receive(c,&total,&header);
            if (!t) continue;
            if (t[13]&4) return false;
            if ((t[13]&0x12)==0x12&&be32(t+8)==c->seq+1) {
                c->ack=be32(t+4)+1; ++c->seq;
                c->mss=(uint16_t)tcp_tx_peer_mss(t+20,header-20);
                if(window)*window=be16(t+14);
                tcp_send(c,0x10,NULL,0);
                return true;
            }
        }
    }
    return false;
}
static bool split_url(const char *url,char *host,uint16_t *port,char path[193]) {
    bool secure=starts(url,"https://");
    const char *start=url+(secure?8:7), *p=start;
    while ((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||
           (*p>='0'&&*p<='9')||*p=='.'||*p=='-') ++p;
    if (p==start||p-start>=128) return false;
    memcpy(host,start,(size_t)(p-start)); host[p-start]=0;
    *port=secure?443:80;
    if (*p==':') {
        unsigned n=0;
        for (++p;*p>='0'&&*p<='9';++p) { n=10*n+(*p-'0'); if (n>65535) return false; }
        if (!n) return false;
        *port=(uint16_t)n;
    }
    if (*p&&*p!='/'&&*p!='?'&&*p!='#') return false;
    size_t used=0;
    if (*p!='/') path[used++]='/';
    for (;*p&&*p!='#';++p) {
        if (used==192||(unsigned char)*p<=32||(unsigned char)*p>=127) return false;
        path[used++]=*p;
    }
    path[used]=0;
    return true;
}
static size_t build_request(char *out,const char *path,const char *host,uint16_t port) {
    const char head[]="GET ", mid[]=" HTTP/1.0\r\nHost: ",
               end[]="\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";
    size_t n=sizeof(head)-1, len=strlen(path);
    memcpy(out,head,n); memcpy(out+n,path,len); n+=len;
    memcpy(out+n,mid,sizeof(mid)-1); n+=sizeof(mid)-1;
    len=strlen(host); memcpy(out+n,host,len); n+=len;
    if (port!=80) {
        char digits[5]; unsigned used=0;
        do { digits[used++]=(char)('0'+port%10); port/=10; } while(port);
        out[n++]=':';
        while (used) out[n++]=digits[--used];
    }
    memcpy(out+n,end,sizeof(end)-1);
    return n+sizeof(end)-1;
}
static const char *http_connect(const char *url,struct tcp *connection,const char *proxy) {
    if (network_disabled()) return tr("Ağ kapalı.","Networking is offline.");
    if (!adapter) return net_name();
    net_configure();
    if (!net_address(false)) return tr("DHCP ile IPv4 adresi alınamadı.","Could not obtain an IPv4 address via DHCP.");
    char host[128], request[512], path[193]; uint16_t port;
    if (!split_url(url,host,&port,path)) return tr("Geçersiz HTTP adresi.","Invalid HTTP address.");
    char proxy_host[128],proxy_path[193];
    uint16_t peer_port=port;
    if (proxy&&(!starts(proxy,"http://")||!split_url(proxy,proxy_host,&peer_port,proxy_path)||
               !eq(proxy_path,"/")||strlen(url)>256)) return "Invalid HTTP proxy";
    char absolute[257];
    if (proxy) {
        size_t n=0;
        while (url[n]&&url[n]!='#') {
            if ((unsigned char)url[n]<=32||(unsigned char)url[n]>=127) return "Invalid URL";
            absolute[n]=url[n];
            ++n;
        }
        absolute[n]=0;
    }
    uint32_t ip=resolve(proxy?proxy_host:host);
    if (!ip) return tr("DNS sunucu adını çözümleyemedi.","DNS could not resolve the hostname.");
    uint32_t hop=(ip&netmask)==(guest&netmask)?ip:gateway;
    if (!hop||!arp(hop)) return tr("Ağ geçidine veya hedefe ulaşılamadı.","Unable to reach the destination or gateway.");
    uint16_t port_source=native_source_port(false);
    if(!port_source)return "No available TCP source port.";
    *connection=(struct tcp){.dest=ip,.seq=0x4f525800u+(uint32_t)next_id*2048u,.src_port=port_source,.dst_port=peer_port,.mss=TCP_TX_DEFAULT_MSS};
    if (!connect_tcp(connection,NULL))
        return tr("HTTP sunucusuna bağlanılamadı.","Unable to connect to the HTTP server.");
    size_t size=build_request(request,proxy?absolute:path,host,port);
    for(size_t sent=0;sent<size;){
        size_t n=size-sent;if(n>connection->mss)n=connection->mss;
        tcp_send(connection,0x18,request+sent,n);
        connection->seq+=(uint32_t)n;sent+=n;
    }
    return NULL;
}

static bool header_matches(const char *text,const char *name) {
    for (;*name;++name,++text) {
        char c=*text;
        if (c>='A'&&c<='Z') c=(char)(c+('a'-'A'));
        if (c!=*name) return false;
    }
    return true;
}
static bool follow_location(char *url,size_t capacity,const char *value,size_t count) {
    if (!count) return false;
    size_t scheme=starts(url,"https://")?8:7;
    size_t prefix=0;
    if (value[0]=='/') {
        prefix=scheme;
        if (count<2||value[1]!='/')
            while (url[prefix]&&url[prefix]!='/'&&url[prefix]!='?'&&url[prefix]!='#') ++prefix;
        else prefix=scheme-2;
    } else if (!header_matches(value,"http://")&&!header_matches(value,"https://")) {
        prefix=scheme;
        size_t slash=0;
        while (url[prefix]&&url[prefix]!='?'&&url[prefix]!='#') {
            if (url[prefix]=='/') slash=prefix;
            ++prefix;
        }
        if (value[0]!='?'&&value[0]!='#') {
            if (slash) prefix=slash+1;
            else if (prefix<capacity-1) url[prefix++]='/';
        }
    }
    if (count>=capacity-prefix) return false;
    memcpy(url+prefix,value,count);
    url[prefix+count]=0;
    return true;
}
static bool read_content_length(const char *value,const char *end,size_t *length) {
    while (value<end&&(*value==' '||*value=='\t')) ++value;
    if (value==end||*value<'0'||*value>'9') return false;
    size_t result=0;
    while (value<end&&*value>='0'&&*value<='9') {
        unsigned digit=(unsigned)(*value++-'0');
        if (result>(SIZE_MAX-digit)/10) return false;
        result=result*10+digit;
    }
    while (value<end&&(*value==' '||*value=='\t')) ++value;
    if (value!=end) return false;
    *length=result;
    return true;
}
struct http_response {
    char headers[8192];
    size_t header_size;
    unsigned status;
    uint32_t content_length, received;
    bool has_length, encoded;
    const char *location;
    size_t location_size;
};
static bool parse_response(struct http_response *response,bool download) {
    const char *line=response->headers;
    if (!starts(line,"HTTP/1.")||line[7]<'0'||line[7]>'9'||line[8]!=' ') return false;
    unsigned status=0;
    for (unsigned i=9;i<12;++i) {
        if (line[i]<'0'||line[i]>'9') return false;
        status=status*10+(unsigned)(line[i]-'0');
    }
    if (status<100||status>599||(line[12]!=' '&&line[12]!='\r')) return false;
    response->status=status;
    bool first=true;
    while (*line) {
        const char *end=line;
        while (*end&&*end!='\r'&&*end!='\n') ++end;
        if (end[0]!='\r'||end[1]!='\n') return false;
        if (line==end) return !first;
        if (!first&&download&&status/100==2) {
            if (header_matches(line,"content-length:")) {
                size_t length;
                if (!read_content_length(line+15,end,&length)||length>UINT32_MAX||
                    (response->has_length&&response->content_length!=length)) return false;
                response->content_length=(uint32_t)length;
                response->has_length=true;
            }
            if (header_matches(line,"transfer-encoding:")) response->encoded=true;
        }
        if (!first&&status/100==3&&header_matches(line,"location:")) {
            const char *value=line+9;
            while (value<end&&(*value==' '||*value=='\t')) ++value;
            const char *last=end;
            while (last>value&&(last[-1]==' '||last[-1]=='\t')) --last;
            response->location=value;
            response->location_size=(size_t)(last-value);
        }
        first=false;
        line=end+2;
    }
    return false;
}
static const char *receive_http_data(struct http_response *response,const uint8_t *data,size_t bytes,
                                     char *page,size_t capacity,bool *done) {
    bool download=page==NULL;
    for (;!response->status&&bytes;--bytes,++data) {
        size_t offset=response->header_size;
        if (!*data||offset+1==sizeof(response->headers))
            return tr("Geçersiz veya çok büyük HTTP başlığı.","Invalid or oversized HTTP header.");
        response->headers[offset]=(char)*data;
        ++response->header_size;
        if (offset<3||memcmp(response->headers+offset-3,"\r\n\r\n",4)) continue;
        response->headers[offset+1]=0;
        if (!parse_response(response,download))
            return tr("Geçersiz HTTP yanıtı.","Invalid HTTP response.");
    }
    if (!response->status) return NULL;
    if (response->status/100!=2) { *done=true; return NULL; }
    if (download) {
        if (response->encoded||response->status==206)
            return tr("Sunucunun aktarım biçimi desteklenmiyor.","Unsupported transfer encoding or partial response.");
        if (bytes>UINT32_MAX-response->received||
            (response->has_length&&bytes>response->content_length-response->received))
            return tr("Sunucu bildirilen dosya boyutunu aştı.","Response exceeds the declared file size or FAT limit.");
        if (bytes&&!disk_download_write(data,bytes))
            return tr("Diske yazılamadı. Boş alanı kontrol edin.","Could not write to disk. Check available space.");
        response->received+=(uint32_t)bytes;
        *done=response->has_length&&response->content_length==response->received;
    } else {
        size_t available=capacity-1-response->received;
        if (bytes>available) bytes=available;
        memcpy(page+response->received,data,bytes);
        response->received+=(uint32_t)bytes;
        page[response->received]=0;
        *done=bytes==available;
    }
    return NULL;
}
static const char *http_once(const char *url,struct http_response *response,char *page,size_t capacity,const char *proxy) {
    struct tcp connection;
    const char *error=http_connect(url,&connection,proxy);
    if (error) return error;
    bool done=false, closed=false;
    for (unsigned idle=0;idle<POLLS*4&&!done;++idle) {
        size_t total; unsigned header;
        const uint8_t *packet=tcp_receive(&connection,&total,&header);
        if (!packet) continue;
        if (packet[13]&4) break;
        size_t payload=total-header;
        if (!payload&&!(packet[13]&1)) continue;
        if (be32(packet+4)==connection.ack) {
            error=receive_http_data(response,packet+header,payload,page,capacity,&done);
            connection.ack+=(uint32_t)payload;
            if (packet[13]&1) { ++connection.ack; closed=done=true; }
            idle=0;
        }
        tcp_send(&connection,0x10,NULL,0);
        if (error) break;
    }
    tcp_send(&connection,0x11,NULL,0);
    if (error) return error;
    if (!response->status)
        return tr("HTTP başlıkları tamamlanamadı.","Incomplete HTTP headers.");
    if (!page&&response->status/100==2&&
        (response->has_length?response->received!=response->content_length:!closed))
        return tr("İndirme tamamlanmadı.","Incomplete download.");
    return NULL;
}
static char web_proxy[160];
static bool proxy_https;
const char *guest_http_proxy(void) { return proxy_https?web_proxy:NULL; }
void enable_proxy_https(void) { proxy_https=true; }
bool set_web_proxy(const char *value) {
    char host[128],path[193];
    uint16_t port;
    if (eq(value,"off")) { proxy_https=false; web_proxy[0]=0; return true; }
    if (strlen(value)>=sizeof(web_proxy)||!starts(value,"http://")||
        !split_url(value,host,&port,path)||!eq(path,"/")) return false;
    proxy_https=false;
    strcopy(web_proxy,value,sizeof(web_proxy));
    return true;
}
static const char *http_request(const char *url,char *page,size_t capacity) {
    char target[384];
    if (strlen(url)>=sizeof(target)) return tr("Adres çok uzun.","The address is too long.");
    strcopy(target,url,sizeof(target));
    if (page) page[0]=0;
    for (unsigned redirect=0;redirect<5;++redirect) {
        if (starts(target,"https://")&&!proxy_https)
            return tr("Bu adres HTTPS gerektiriyor. Basic Web henüz TLS desteklemiyor.",
                      "This address requires HTTPS. Basic Web does not yet support TLS.");
        if (!starts(target,"http://")&&!starts(target,"https://")) return tr("Geçersiz HTTP adresi.","Invalid HTTP address.");
        struct http_response response={0};
        const char *error=http_once(target,&response,page,capacity,*web_proxy?web_proxy:NULL);
        if (error) return error;
        if (response.status/100==2) {
            if (page) print("Basic Web: HTTP sayfasi alindi.\n");
            return NULL;
        }
        if (response.status/100!=3||!response.location||
            !follow_location(target,sizeof(target),response.location,response.location_size))
            return tr("Sunucu başarılı bir HTTP yanıtı vermedi.","The server did not return a successful HTTP response.");
    }
    return tr("Çok fazla HTTP yönlendirmesi.","Too many HTTP redirects.");
}
const char *http_get(const char *url,char *body,size_t cap) {
    return cap?http_request(url,body,cap):tr("HTTP arabelleği yok.","No HTTP buffer.");
}
const char *http_download(const char *url) {
    return http_request(url,NULL,0);
}

/* Outbound IPv4 endpoints for the ELF ABI. Keep each next-hop MAC with
 * its connection since native DNS and ARP share the global packet buffer. */
/* Source port ownership is shared by all live endpoints in this kernel.
   TCP and UDP have separate port spaces; reject conflicting binds. */
static uint8_t udp_ports[8192],tcp_ports[8192];
static uint8_t *port_map(bool udp){return udp?udp_ports:tcp_ports;}
static bool port_used(bool udp,uint16_t port){return (port_map(udp)[port>>3]&(1u<<(port&7)))!=0;}
static void port_set(bool udp,uint16_t port,bool used){
    uint8_t *p=&port_map(udp)[port>>3],bit=(uint8_t)(1u<<(port&7));
    if(used)*p|=bit;else *p&=(uint8_t)~bit;
}
static uint16_t reserve_port(bool udp,uint16_t requested){
    if(requested){if(port_used(udp,requested))return 0;port_set(udp,requested,true);return requested;}
    uint16_t seed;
    if(!rng_read((uint8_t *)&seed,sizeof(seed)))seed=++local_port;
    for(unsigned i=0;i<16384;i++){
        uint16_t port=(uint16_t)(49152+((seed+i)&16383));
        if(!port_used(udp,port)){port_set(udp,port,true);return port;}
    }
    return 0;
}
int inet_bind(struct inet_endpoint *e,const uint8_t *addr){
    if(be16(addr)!=512)return -97;
    if(e->c.src_port)return -22;
    uint32_t local=be32(addr+4);uint16_t requested=be16(addr+2);
    if(local){net_configure();if(!net_address(false)||local!=guest)return -99;}
    if(requested&&requested<1024)return -13; /* no privileged listener admission */
    uint16_t port=reserve_port(e->udp,requested);
    if(!port)return -98;
    e->c.src_port=port;e->local_address=local;
    print(e->udp?"UDP bind port=":"TCP bind port=");number(port);print("\n");
    return 0;
}
static int inet_autobind(struct inet_endpoint *e){
    if(e->c.src_port)return 0;
    uint16_t port=reserve_port(e->udp,0);
    if(!port)return -98;
    e->c.src_port=port;
    return 0;
}
static bool inet_tx_clock(uint64_t *ms);
static void inet_poll(struct inet_endpoint *e);
/* EOF and terminal error are separate: report the pending socket error once,
   while retaining the closed state for subsequent poll and read operations. */
static void inet_terminal_failure(struct inet_endpoint *e,unsigned error){
    e->reset=e->eof=true;e->terminal_error=error;
    ++e->read_epoch;++e->tx.write_epoch;
}
static unsigned inet_take_terminal_error(struct inet_endpoint *e){
    unsigned error=e->terminal_error;e->terminal_error=0;
    e->keep.error_pending=false;return error;
}
static unsigned inet_keep_count_active;
bool inet_keep_active(void){return inet_keep_count_active!=0;}
static void inet_keep_activity(struct inet_endpoint *e){
    if(e->udp||!e->keep.enabled)return;
    uint64_t now;if(inet_tx_clock(&now))tcp_keep_activity(&e->keep,now);
}
int inet_keep_option(struct inet_endpoint *e,unsigned level,unsigned option,uint32_t *value,bool set){
    struct tcp_keep_state *k=&e->keep;
    if(level==1&&option==9){ /* SOL_SOCKET SO_KEEPALIVE */
        if(!set){*value=k->enabled;return 0;}
        bool on=*value!=0;
        if(!e->udp&&on!=k->enabled){
            if(on)++inet_keep_count_active;else if(inet_keep_count_active)--inet_keep_count_active;
        }
        k->enabled=on;k->due_ms=0;k->probes=0;
        if(on)inet_keep_activity(e);
        return 0;
    }
    if(level!=6||e->udp)return -92;
    if(option==4){ /* TCP_KEEPIDLE */
        if(!set){*value=tcp_keep_idle(k);return 0;}
        if(!*value||*value>32767)return -22;
        k->idle=(uint16_t)*value;
    }else if(option==5){ /* TCP_KEEPINTVL */
        if(!set){*value=tcp_keep_interval(k);return 0;}
        if(!*value||*value>32767)return -22;
        k->interval=(uint16_t)*value;
    }else if(option==6){ /* TCP_KEEPCNT */
        if(!set){*value=tcp_keep_count(k);return 0;}
        if(!*value||*value>127)return -22;
        k->count=(uint8_t)*value;
    }else return -92;
    k->due_ms=0;k->probes=0;inet_keep_activity(e);return 0;
}
static void inet_keep_tick(struct inet_endpoint *e){
    if(e->udp||!e->keep.enabled||!e->c.dest||e->connecting||e->connect_failed||
       e->reset||e->eof||e->tx.used)return;
    uint64_t now;if(!inet_tx_clock(&now))return;
    enum tcp_keep_action action=tcp_keep_tick(&e->keep,now);
    if(action==TCP_KEEP_TIMEOUT){
        inet_terminal_failure(e,110);
        print("BASICOS_TCP_KEEPALIVE_TIMEOUT\n");return;
    }
    if(action==TCP_KEEP_PROBE){
        /* RFC 1122: an ACK-only probe with SND.NXT-1 elicits the peer's
           actual ACK without adding application data or advancing sequence. */
        struct tcp probe=e->c;--probe.seq;memcpy(peer,e->route,6);
        tcp_send(&probe,16,NULL,0);
        static unsigned reported;
        if(reported++<32){print("BASICOS_TCP_KEEPALIVE_SENT port=");number(e->c.src_port);
            print(" probe=");number(e->keep.probes);print("\n");}
    }
}
/* Nonblocking transport work does not depend on SO_KEEPALIVE. */
bool inet_tcp_service(struct inet_endpoint *e){
    if(e->udp||e->reset||e->connect_failed||!e->c.dest||!e->c.src_port||
       (e->eof&&!e->tx.used))return false;
    inet_poll(e);
    return true;
}

static void inet_connect_transmit(struct inet_endpoint *e,uint64_t now){
    memcpy(peer,e->route,6);
    tcp_send(&e->c,2,NULL,0);
    ++e->connect_attempts;e->connect_due_ms=now+2000u;
}
int inet_connect_mode(struct inet_endpoint *e,const uint8_t *addr,bool nonblock) {
    if(be16(addr)==0&&e->udp){e->c.dest=0;e->c.dst_port=0;return 0;}
    if (be16(addr)!=512) return -97;
    if(!e->udp){
        if(e->connecting)return -114; /* EALREADY */
        if(e->connect_failed)return -(int)(e->connect_error?e->connect_error:107);
        if(e->c.dest)return -106;
    }
    net_configure();
    if (!net_address(false)) return -100;
    uint32_t dst=be32(addr+4),hop=(dst&netmask)==(guest&netmask)?dst:gateway;
    if (!dst||!hop||!be16(addr+2)||!arp(hop)) return -113;
    int bound=inet_autobind(e);if(bound)return bound;
    struct tcp c={.dest=dst,.seq=0x4f525800u+(uint32_t)next_id*2048u,
        .src_port=e->c.src_port,.dst_port=be16(addr+2),.mss=TCP_TX_DEFAULT_MSS,
        .rx_window=(uint16_t)sizeof(e->buf),.dynamic_window=!e->udp};
    if(!e->udp&&nonblock){
        uint64_t now;if(!inet_tx_clock(&now))return -5;
        e->c=c;memcpy(e->route,peer,6);
        e->connecting=true;e->connect_attempts=0;e->connect_error=0;
        inet_connect_transmit(e,now);
        return -115; /* EINPROGRESS; poll and SO_ERROR observe the actual SYN reply. */
    }
    uint16_t window=0;
    if (!e->udp&&!connect_tcp(&c,&window)) { print("TCP connect failed dest=");number(dst);print(" port=");number(c.dst_port);print("\n");return -111; }
    e->c=c;
    if(!e->udp)e->tx=(struct tcp_tx_state){.base=c.seq,.window=window};
    inet_keep_activity(e);
    memcpy(e->route,peer,6);
    print(e->udp?"UDP connected dest=":"TCP connected dest=");number(dst);print(" port=");number(c.dst_port);print("\n");
    return 0;
}
int inet_connect(struct inet_endpoint *e,const uint8_t *addr){return inet_connect_mode(e,addr,false);}
bool inet_peer_connected(const struct inet_endpoint *e){
    return e->c.dest&&!e->connecting&&!e->connect_failed&&!e->reset;
}
void inet_name(struct inet_endpoint *e,uint8_t *out,bool remote) {
    memset(out,0,16);
    out[0]=2;
    put16(out+2,remote?e->c.dst_port:e->c.src_port);
    put32(out+4,remote?e->c.dest:e->c.dest?guest:e->local_address);
}
void inet_received_name(struct inet_endpoint *e,uint8_t *out){
    if(!e->udp){inet_name(e,out,true);return;}
    memset(out,0,16);out[0]=2;
    put16(out+2,e->received_port);put32(out+4,e->received_address);
}
static bool inet_tx_clock(uint64_t *ms){
#ifdef __x86_64__
    return guest_monotonic_ms(ms);
#else
    uint64_t sec;
    if(!rtc_epoch(&sec)||sec>UINT64_MAX/1000)return false;
    *ms=sec*1000;return true;
#endif
}
static void inet_tx_arm(struct inet_endpoint *e){
    if(!e->tx.used){e->tx.due_ms=0;return;}
    uint64_t now;
    if(!e->tx.due_ms&&inet_tx_clock(&now))e->tx.due_ms=now+tcp_tx_rto(e->tx.retries);
}
/* Retain unacknowledged bytes and retransmit the oldest missing segment.
   Never advance the original sequence number for a retransmission. */
static void inet_tx_retry(struct inet_endpoint *e){
    if(e->udp||e->reset||!e->tx.used)return;
    inet_tx_arm(e);
    uint64_t now;
    if(!e->tx.due_ms||!inet_tx_clock(&now)||now<e->tx.due_ms)return;
    if(e->tx.retries>=TCP_TX_RETRY_MAX){
        inet_terminal_failure(e,110);
        print("TCP transmit timeout\n");return;
    }
    struct tcp retrans=e->c;retrans.seq=e->tx.base;
    unsigned mss=e->c.mss?e->c.mss:TCP_TX_DEFAULT_MSS;
    unsigned bytes=e->tx.used>mss?mss:e->tx.used;
    memcpy(peer,e->route,6);
    tcp_send(&retrans,24,(const char *)e->tx_data,bytes);
    ++e->tx.retries;e->tx.due_ms=now+tcp_tx_rto(e->tx.retries);
    print("TCP retransmit bytes=");number(bytes);print(" retry=");number(e->tx.retries);print("\n");
}
static void inet_connect_fail(struct inet_endpoint *e,unsigned error){
    e->connecting=false;e->connect_failed=true;e->connect_error=error;e->connect_due_ms=0;
    ++e->read_epoch;++e->tx.write_epoch;
}
static void inet_connect_poll(struct inet_endpoint *e){
    size_t total;unsigned h;
    const uint8_t *t=tcp_receive_mode(&e->c,&total,&h,false);
    if(t&&(t[13]&4)&&(t[13]&16)&&be32(t+8)==e->c.seq+1){
        inet_connect_fail(e,111);return; /* ECONNREFUSED */
    }
    if(t&&(t[13]&0x12)==0x12&&be32(t+8)==e->c.seq+1){
        e->c.ack=be32(t+4)+1;++e->c.seq;
        e->c.mss=(uint16_t)tcp_tx_peer_mss(t+20,h-20);
        e->tx=(struct tcp_tx_state){.base=e->c.seq,.window=be16(t+14),.write_epoch=1};
        memcpy(peer,e->route,6);tcp_send(&e->c,16,NULL,0);
        e->connecting=false;e->connect_due_ms=0;
        inet_keep_activity(e);
        print("TCP nonblocking connected dest=");number(e->c.dest);print(" port=");number(e->c.dst_port);
        print(" mss=");number(e->c.mss);print(" rx_window=");number(e->c.rx_window);print("\n");
        return;
    }
    uint64_t now;
    if(!inet_tx_clock(&now)){inet_connect_fail(e,5);return;}
    if(now<e->connect_due_ms)return;
    if(e->connect_attempts>=3){inet_connect_fail(e,110);return;}
    inet_connect_transmit(e,now);
}
static void inet_poll(struct inet_endpoint *e) {
    struct tcp *c=&e->c;
    if(!c->src_port||e->reset||e->connect_failed||(e->eof&&!e->tx.used)||network_disabled())return;
    if(e->connecting){inet_connect_poll(e);return;}
    size_t total;
    if (e->udp) {
        if (e->datagram_ready) return;
        uint32_t from;
        const uint8_t *u=ip_receive_port_mode(c->dest,17,c->dst_port,c->src_port,&total,&from,false);
        if (!u||total<8||be16(u+4)<8||be16(u+4)>total) return;
        e->used=be16(u+4)-8;e->received_address=from;e->received_port=be16(u);
        e->datagram_ready=true;memcpy(e->buf,u+8,e->used);++e->read_epoch;
        return;
    }
    if(!c->dest)return;
    unsigned h;
    const uint8_t *t=tcp_receive_mode(c,&total,&h,false);
    if (!t) {inet_tx_retry(e);inet_keep_tick(e);return;}
    if (t[13]&4) { inet_terminal_failure(e,104);return; }
    bool valid_peer_ack=(t[13]&16)&&be32(t+4)==c->ack&&
        be32(t+8)-e->tx.base<=e->tx.used;
    if(valid_peer_ack&&e->keep.enabled){
        if(e->keep.probes){
            static unsigned reported;
            if(reported++<32){print("BASICOS_TCP_KEEPALIVE_ACK port=");number(c->src_port);print("\n");}
        }
        inet_keep_activity(e);
    }
    if(t[13]&16){
        unsigned consumed=0;
        if(tcp_tx_ack(&e->tx,be32(t+8),be16(t+14),&consumed)){
            if(consumed)memmove(e->tx_data,e->tx_data+consumed,e->tx.used);
            inet_tx_arm(e);
        }
    }
    size_t n=total-h;
    if (!n&&!(t[13]&1)) {inet_tx_retry(e);return;}
    if (be32(t+4)==c->ack&&n<=sizeof(e->buf)-e->used) {
        memcpy(e->buf+e->used,t+h,n);
        e->used+=n;
        c->ack+=n;
        if (t[13]&1) { ++c->ack; e->eof=true; }
        ++e->read_epoch;
    }
    c->rx_window=(uint16_t)(sizeof(e->buf)-e->used);
    memcpy(peer,e->route,6);
    tcp_send(c,16,NULL,0);
    inet_tx_retry(e);
}
unsigned inet_socket_error(struct inet_endpoint *e){
    inet_poll(e);
    if(e->connect_failed){unsigned error=e->connect_error;e->connect_error=0;return error;}
    return inet_take_terminal_error(e);
}
unsigned inet_ready(struct inet_endpoint *e) {
    inet_poll(e);
    if(e->connecting)return 0;
    /* A completed, failed stream connection is hung up and readable/
       writable so poll users can finish the operation. SO_ERROR consumes
       the pending error, but not the hangup state. */
    if(e->connect_failed)return 1|4|16|(e->connect_error?8:0);
    if(e->reset)return 1|4|16|(e->terminal_error?8:0);
    unsigned write=e->udp||!e->c.dest||tcp_tx_room(&e->tx)?4:0;
    return (e->used||e->datagram_ready||e->eof?1:0)|write;
}
int inet_send(struct inet_endpoint *e,const uint8_t *data,size_t n) {
    if (network_disabled()) return -100;
    if (!e->c.dest) return -107;
    if(!e->udp)inet_poll(e);
    if(e->connecting)return -11;
    if(e->connect_failed)return -(int)(e->connect_error?e->connect_error:107);
    if(e->reset){unsigned error=inet_take_terminal_error(e);return error?-(int)error:-32;}
    memcpy(peer,e->route,6);
    if (e->udp) {
        if (n>1472) return -90;
        uint8_t p[1514];
        ip_header(p,e->c.dest,17,n+8);
        put16(p+34,e->c.src_port); put16(p+36,e->c.dst_port);
        put16(p+38,n+8); put16(p+40,0);
        memcpy(p+42,data,n);
        transmit(p,n+42);
    } else {
        if(!n)return 0;
        unsigned room=tcp_tx_room(&e->tx);
        if(!room)return -11;
        if(n>room)n=room;
        unsigned mss=e->c.mss?e->c.mss:TCP_TX_DEFAULT_MSS;
        if(n>mss)n=mss;
        e->c.rx_window=(uint16_t)(sizeof(e->buf)-e->used);
        memcpy(e->tx_data+e->tx.used,data,n);
        e->tx.used+=(uint16_t)n;
        tcp_send(&e->c,24,(const char *)data,n);
        static bool segment_reported;
        if(n>512&&!segment_reported){segment_reported=true;print("BASICOS_TCP_LARGE_SEGMENT bytes=");number(n);print("\n");}
        e->c.seq+=(uint32_t)n;
        inet_keep_activity(e);
        inet_tx_arm(e);
    }
    return n;
}
int inet_sendto(struct inet_endpoint *e,const uint8_t *addr,const uint8_t *data,size_t n){
    if(!e->udp)return -95;
    uint32_t old_dest=e->c.dest;uint16_t old_port=e->c.dst_port;
    uint8_t old_route[6];memcpy(old_route,e->route,6);
    int rc=inet_connect(e,addr);
    if(!rc)rc=inet_send(e,data,n);
    e->c.dest=old_dest;e->c.dst_port=old_port;memcpy(e->route,old_route,6);
    return rc;
}
int inet_recv(struct inet_endpoint *e,uint8_t *data,size_t n,bool peek) {
    if (!n&&!e->udp) return 0;
    if (!e->udp&&!e->c.dest) return -107;
    if (!e->used&&!e->datagram_ready) inet_poll(e);
    if(e->connecting)return -11;
    if(e->connect_failed)return -(int)(e->connect_error?e->connect_error:107);
    if(!e->used&&!e->datagram_ready){
        unsigned error=inet_take_terminal_error(e);
        return error?-(int)error:e->eof?0:-11;
    }
    if (n>e->used) n=e->used;
    if(n)memcpy(data,e->buf,n);
    if (!peek) {
        if(e->udp){e->used=0;e->datagram_ready=false;}
        else{
            e->used-=n;memmove(e->buf,e->buf+n,e->used);
            /* Re-open the actual advertised receive window when the app
               drains it. A zero window cannot strand the peer indefinitely. */
            unsigned window=sizeof(e->buf)-e->used,prior=e->c.rx_window;
            unsigned mss=e->c.mss?e->c.mss:TCP_TX_DEFAULT_MSS;
            if(n&&!e->eof&&window>prior&&(window-prior>=mss||prior<mss)){
                e->c.rx_window=(uint16_t)window;memcpy(peer,e->route,6);
                tcp_send(&e->c,16,NULL,0);
            }
        }
    }
    return n;
}
/* Closing the last file descriptor must not forget a TCP tuple before
   its peer responds to FIN. Retain only bounded transport metadata (no
   payload/application state) and keep the port reserved for 60 seconds.
   This also lets us ACK retransmitted peer FINs during TIME_WAIT. */
#ifdef __x86_64__
enum { TCP_CLOSING_SLOTS=64, TCP_CLOSING_MS=60000 };
static struct tcp_closing {
    struct tcp c;
    uint64_t expires, retry_due;
    uint8_t route[6], retries;
    bool peer_fin, local_acked;
} tcp_closing[TCP_CLOSING_SLOTS];
static unsigned tcp_closing_count,tcp_closing_cursor;
bool inet_closing_active(void){return tcp_closing_count!=0;}
static void inet_closing_drop(struct tcp_closing *x){
    if(!x->expires)return;
    purge_transport(6,x->c.src_port);
    port_set(false,x->c.src_port,false);
    *x=(struct tcp_closing){0};
    if(tcp_closing_count)--tcp_closing_count;
}
static bool inet_closing_begin(struct inet_endpoint *e){
    uint64_t now;
    if(e->tx.used||!e->c.src_port||!inet_tx_clock(&now))return false;
    struct tcp_closing *x=NULL;
    for(unsigned i=0;i<TCP_CLOSING_SLOTS;i++){
        if(tcp_closing[i].expires&&tcp_closing[i].expires<=now)inet_closing_drop(&tcp_closing[i]);
        if(!tcp_closing[i].expires&&!x)x=&tcp_closing[i];
    }
    if(!x)return false;
    x->c=e->c;memcpy(x->route,e->route,6);
    x->expires=now+TCP_CLOSING_MS;x->retry_due=now+1000;
    x->peer_fin=e->eof;
    ++tcp_closing_count;
    memcpy(peer,x->route,6);tcp_send(&x->c,17,NULL,0);++x->c.seq;
    e->c.src_port=0; /* ownership of the reserved port moved to x */
    return true;
}
void inet_closing_service(uint64_t now){
    unsigned serviced=0;
    for(unsigned scanned=0;scanned<TCP_CLOSING_SLOTS&&serviced<8;++scanned){
        struct tcp_closing *x=&tcp_closing[tcp_closing_cursor++%TCP_CLOSING_SLOTS];
        if(!x->expires)continue;
        if(x->expires<=now){inet_closing_drop(x);continue;}
        ++serviced;
        if(network_disabled())continue;
        unsigned h;size_t total;
        const uint8_t *t=tcp_receive_mode(&x->c,&total,&h,false);
        bool progress=false;
        if(t){
            uint8_t flags=t[13];uint32_t seq=be32(t+4),ack=be32(t+8);
            size_t n=total-h;
            /* Accept only an exact ACK or sequence in this closed tuple. */
            if((flags&4)&&seq==x->c.ack){inet_closing_drop(x);continue;}
            if((flags&16)&&ack==x->c.seq)x->local_acked=true;
            if(!x->peer_fin&&seq==x->c.ack&&(n||(flags&1))){
                x->c.ack+=(uint32_t)n;
                if(flags&1){++x->c.ack;x->peer_fin=true;}
                progress=true;
            }else if(x->peer_fin&&(flags&1)&&seq+(uint32_t)n+1==x->c.ack)progress=true;
            if(progress){
                memcpy(peer,x->route,6);tcp_send(&x->c,16,NULL,0);
            }
        }
        if(!x->local_acked&&now>=x->retry_due&&x->retries<3){
            struct tcp fin=x->c;--fin.seq;
            memcpy(peer,x->route,6);tcp_send(&fin,17,NULL,0);
            x->retry_due=now+(1000u<<++x->retries);
        }
    }
}
// 32-bit recovery retains its previous immediate-close behavior.
#else
bool inet_closing_active(void){return false;}
void inet_closing_service(uint64_t now){(void)now;}
static bool inet_closing_begin(struct inet_endpoint *e){(void)e;return false;}
#endif
void inet_close(struct inet_endpoint *e) {
    uint32_t off=0;(void)inet_keep_option(e,1,9,&off,true);
    if (e->c.dest&&!e->udp&&!e->reset&&!e->connecting&&!e->connect_failed&&!network_disabled()) {
        if(!inet_closing_begin(e)){
            memcpy(peer,e->route,6);
            tcp_send(&e->c,17,NULL,0);
        }
    }
    if(e->c.src_port){
        purge_transport(e->udp?17:6,e->c.src_port);
        port_set(e->udp,e->c.src_port,false);e->c.src_port=0;
    }
}

/* Caller supplies expected+2 bytes so an oversized payload cannot be truncated
   to the expected length. Only the pinned catalog may supply the digest. */
const char *http_package(const char *url,uint8_t *data,size_t expected,const char *digest,const char *proxy) {
    struct http_response response={0};
    if (expected>UINT32_MAX-2||!starts(url,"http://")) return "Invalid package URL or size";
    const char *error=http_once(url,&response,(char *)data,expected+2,proxy);
    if (error) return error;
    if (response.status!=200||response.received!=expected) return "Package download incomplete";
    if (!package_digest_ok(data,expected,digest)) return "Package SHA-256 mismatch";
    return NULL;
}

bool gateway_time(uint32_t *seconds) {
    if (!proxy_https||network_disabled()) return false;
    struct http_response response={0};
    char body[16]={0};
    if (http_once("http://clock.basicos.invalid/utc",&response,body,sizeof(body),web_proxy)||
        response.status!=200||strlen(body)!=10) return false;
    uint64_t t=0;
    for (unsigned i=0;i<10;i++) {
        if (body[i]<'0'||body[i]>'9') return false;
        t=t*10+body[i]-'0';
    }
    if (t>=4102444800u||t<946684800u) return false;
    *seconds=(uint32_t)t;
    return true;
}
bool network_time(uint32_t *seconds) {
    net_configure();
    if (!net_address(false)) return false;
    uint32_t dest=resolve("time.windows.com");
    if (!dest||!arp((dest&netmask)==(guest&netmask)?dest:gateway)) return false;
    uint8_t frame[90]={0},nonce[16];
    uint8_t *udp=frame+34;
    security_nonce(nonce);
    uint16_t port=native_source_port(true);if(!port)return false;
    put16(udp,port); put16(udp+2,123); put16(udp+4,56);
    udp[8]=0x23;
    memcpy(udp+48,nonce,8);
    ip_header(frame,dest,17,56);
    transmit(frame,sizeof(frame));
    for (unsigned i=0;i<POLLS;++i) {
        size_t n;
        const uint8_t *p=ip_receive_port(dest,17,123,port,&n,NULL);
        if (!p||n<56||be16(p)!=123||be16(p+2)!=port||
            be16(p+4)<56||be16(p+4)>n||memcmp(p+32,nonce,8)) continue;
        if ((p[8]&7)!=4||(p[8]>>6)==3||!p[9]||p[9]>15||!be32(p+48)) continue;
        uint32_t unix_time=be32(p+48)-2208988800u;
        if (unix_time<946684800u||unix_time>=4102444800u) continue;
        *seconds=unix_time;
        return true;
    }
    return false;
}
