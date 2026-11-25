/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

/* QEMU's user-mode IPv4 network. The guest has a fixed address on this network. */
#define GUEST 0x0a00020fu
#define GATEWAY 0x0a000202u
#define DNS 0x0a000203u
#define RING_SIZE 8192
#define POLLS 175000u
static uint8_t rx[RING_SIZE+16+1536] __attribute__((aligned(16)));
static uint8_t tx[4][1536] __attribute__((aligned(16)));
static uint8_t mac[6], peer[6], frame[1536];
static uint16_t nic, rx_pos, next_id, local_port=49151;
static unsigned tx_pos;
static bool online;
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
bool net_init(void) {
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
    return online=true;
}
static void transmit(const uint8_t *data,size_t len) {
    unsigned slot=tx_pos++%4;
    if (len>sizeof(tx[slot])) return;
    for (unsigned i=0;!(inl(nic+0x10+4*slot)&0x2000);++i) if (i==10000) return;
    memcpy(tx[slot],data,len);
    if (len<60) { memset(tx[slot]+len,0,60-len); len=60; }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outl(nic+0x20+4*slot,(uint32_t)(uintptr_t)tx[slot]);
    outl(nic+0x10+4*slot,(uint32_t)len);
}
static size_t receive(void) {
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
static void ethernet(uint8_t *p,const uint8_t *dest,uint16_t protocol) {
    memcpy(p,dest,6); memcpy(p+6,mac,6); put16(p+12,protocol);
}
static void arp_packet(uint8_t *p,const uint8_t *dest,uint16_t op,uint32_t target_ip) {
    ethernet(p,dest,0x0806);
    put16(p+14,1); put16(p+16,0x0800); p[18]=6; p[19]=4;
    put16(p+20,op);
    memcpy(p+22,mac,6); put32(p+28,GUEST);
    if (op==1) memset(p+32,0,6); else memcpy(p+32,dest,6);
    put32(p+38,target_ip);
}
static void arp_reply(size_t len) {
    if (len>=42&&be16(frame+12)==0x0806&&be16(frame+20)==1&&be32(frame+38)==GUEST) {
        uint8_t p[42];
        arp_packet(p,frame+22,2,be32(frame+28));
        transmit(p,sizeof(p));
    }
}
static bool arp(uint32_t addr) {
    uint8_t p[42], broadcast[6]={255,255,255,255,255,255};
    arp_packet(p,broadcast,1,addr);
    for (unsigned attempt=0;attempt<3;++attempt) {
        transmit(p,sizeof(p));
        for (unsigned i=0;i<POLLS;++i) {
            size_t len=receive();
            if (len>=42&&be16(frame+12)==0x0806&&be16(frame+20)==2&&
                be32(frame+28)==addr&&be32(frame+38)==GUEST) {
                memcpy(peer,frame+22,6);
                return true;
            }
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
    put32(ip+12,GUEST); put32(ip+16,dest);
    put16(ip+10,checksum(ip,20,0));
}
static const uint8_t *ip_receive(uint32_t source,uint8_t proto,size_t *length) {
    size_t got=receive();
    arp_reply(got);
    if (got<34||be16(frame+12)!=0x0800) return NULL;
    const uint8_t *ip=frame+14;
    unsigned ihl=(ip[0]&15)*4u, total=be16(ip+2);
    if ((ip[0]>>4)!=4||ihl<20||ihl>total||total>got-14||
        (be16(ip+6)&0x3fff)||ip[9]!=proto||be32(ip+12)!=source||be32(ip+16)!=GUEST) return NULL;
    *length=total-ihl;
    return ip+ihl;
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
    if (!arp(DNS)) return 0;
    uint8_t request[512]={0};
    uint8_t *udp=request+34, *dns=udp+8;
    const unsigned id=0x4f58;
    uint16_t source=++local_port;
    put16(dns,id); put16(dns+2,0x0100); put16(dns+4,1);
    size_t n=12;
    const char *start=host;
    for (const char *p=host;;++p) if (*p=='.'||!*p) {
        size_t label=(size_t)(p-start);
        if (!label||label>63||n+label+6>sizeof(request)-42) return 0;
        dns[n++]=(uint8_t)label;
        memcpy(dns+n,start,label); n+=label;
        if (!*p) break;
        start=p+1;
    }
    dns[n++]=0; put16(dns+n,1); put16(dns+n+2,1); n+=4;
    put16(udp,source); put16(udp+2,53); put16(udp+4,(uint16_t)(n+8));
    ip_header(request,DNS,17,(uint16_t)(n+8));
    for (unsigned attempt=0;attempt<2;++attempt) {
        transmit(request,42+n);
        for (unsigned i=0;i<POLLS;++i) {
            size_t received;
            const uint8_t *reply=ip_receive(DNS,17,&received);
            if (!reply||received<20||be16(reply)!=53||be16(reply+2)!=source) continue;
            size_t payload=be16(reply+4);
            if (payload<20||payload>received) continue;
            reply+=8; payload-=8;
            if (be16(reply)!=id||!(reply[2]&0x80)||(reply[3]&15)||be16(reply+4)!=1) return 0;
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
struct tcp { uint32_t dest, seq, ack; uint16_t src_port,dst_port; };
static void tcp_send(struct tcp *c,uint8_t flags,const char *payload,size_t len) {
    uint8_t p[600], *t=p+34;
    unsigned header=(flags&2)?24:20;
    if (len>sizeof(p)-34-header) return;
    ip_header(p,c->dest,6,(uint16_t)(header+len));
    memset(t,0,header);
    put16(t,c->src_port); put16(t+2,c->dst_port); put32(t+4,c->seq);
    put32(t+8,c->ack); t[12]=(uint8_t)(header<<2); t[13]=flags;
    put16(t+14,8192);
    if (flags&2) { t[20]=2; t[21]=4; put16(t+22,1460); }
    if (len) memcpy(t+header,payload,len);
    uint32_t pseudo=(GUEST>>16)+(GUEST&65535)+(c->dest>>16)+(c->dest&65535)+6+(uint32_t)(header+len);
    put16(t+16,checksum(t,header+len,pseudo));
    transmit(p,34+header+len);
}
static const uint8_t *tcp_receive(struct tcp *c,size_t *total,unsigned *header) {
    const uint8_t *p=ip_receive(c->dest,6,total);
    if (!p||*total<20||be16(p)!=c->dst_port||be16(p+2)!=c->src_port) return NULL;
    *header=(p[12]>>4)*4u;
    if (*header<20||*header>*total) return NULL;
    return p;
}
static bool connect_tcp(struct tcp *c) {
    for (unsigned attempt=0;attempt<3;++attempt) {
        tcp_send(c,2,NULL,0);
        for (unsigned i=0;i<POLLS;++i) {
            size_t total; unsigned header;
            const uint8_t *t=tcp_receive(c,&total,&header);
            if (!t) continue;
            if (t[13]&4) return false;
            if ((t[13]&0x12)==0x12&&be32(t+8)==c->seq+1) {
                c->ack=be32(t+4)+1; ++c->seq;
                tcp_send(c,0x10,NULL,0);
                return true;
            }
        }
    }
    return false;
}
static bool split_url(const char *url,char *host,uint16_t *port,const char **path) {
    const char *start=url+7, *p=start;
    while ((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||
           (*p>='0'&&*p<='9')||*p=='.'||*p=='-') ++p;
    if (p==start||p-start>=128) return false;
    memcpy(host,start,(size_t)(p-start)); host[p-start]=0;
    *port=80;
    if (*p==':') {
        unsigned n=0;
        for (++p;*p>='0'&&*p<='9';++p) { n=10*n+(*p-'0'); if (n>65535) return false; }
        if (!n) return false;
        *port=(uint16_t)n;
    }
    if (*p&&*p!='/') return false;
    *path=*p?p:"/";
    for (;*p;++p) if ((unsigned char)*p<=32||(unsigned char)*p>=127) return false;
    return true;
}
static size_t build_request(char *out,const char *path,const char *host,uint16_t port) {
    const char head[]="GET ", mid[]=" HTTP/1.0\r\nHost: ", end[]="\r\nConnection: close\r\n\r\n";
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
const char *http_get(const char *url,char *body,size_t cap) {
    if (!online) return "RTL8139 ag aygiti bulunamadi.";
    char host[128], request[512]; uint16_t port; const char *path;
    if (!split_url(url,host,&port,&path)||strlen(path)>192) return "Gecersiz HTTP adresi.";
    uint32_t ip=resolve(host);
    if (!ip) return "Sunucu adi cozumlenemedi.";
    uint32_t hop=(ip&0xffffff00)==(GUEST&0xffffff00)?ip:GATEWAY;
    if (!arp(hop)) return "Ag gecidine ulasilamadi.";
    struct tcp c={ip,0x4f525800u+(uint32_t)next_id*2048u,0,++local_port,port};
    if (!connect_tcp(&c)) return "HTTP sunucusuna baglanilamadi.";
    size_t req=build_request(request,path,host,port), used=0;
    tcp_send(&c,0x18,request,req); c.seq+=(uint32_t)req;
    bool complete=false;
    for (unsigned idle=0;idle<POLLS*4 && !complete;++idle) {
        size_t total; unsigned header;
        const uint8_t *t=tcp_receive(&c,&total,&header);
        if (!t) continue;
        if (t[13]&4) break;
        size_t payload=total-header;
        if (!payload&&!(t[13]&1)) continue;
        if (be32(t+4)==c.ack) {
            size_t take=payload<cap-1-used?payload:cap-1-used;
            memcpy(body+used,t+header,take); used+=take;
            c.ack+=(uint32_t)payload;
            if (t[13]&1) { ++c.ack; complete=true; }
            if (used==cap-1) complete=true;
            idle=0;
        }
        tcp_send(&c,0x10,NULL,0);
    }
    tcp_send(&c,0x11,NULL,0);
    body[used]=0;
    if (!used) return "HTTP yaniti alinamadi.";
    if (!starts(body,"HTTP/1.")) return "Gecersiz HTTP yaniti.";
    if (used<12||body[9]!='2') {
        if (used>=12&&body[9]=='3') return "Sunucu yonlendirme istiyor. Dogrudan HTTP adresini kullanin.";
        return "Sunucu 2xx durum kodu dondurmedi.";
    }
    for (size_t i=0;i+4<=used;++i) if (!memcmp(body+i,"\r\n\r\n",4)) {
        for (size_t j=0;j<used-i-4;++j) body[j]=body[j+i+4];
        body[used-i-4]=0;
        print("Basic Web: HTTP sayfasi alindi.\n");
        return NULL;
    }
    return "HTTP basliklari tamamlanamadi.";
}
