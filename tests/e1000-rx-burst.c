/* SPDX-License-Identifier: GPL-2.0-only */
/* Real guest probe: gcc -O2 -static -no-pie tests/e1000-rx-burst.c -o rx-burst-probe.elf
 * Run tools/e1000-rx-test-host.py on the hypervisor host before launching the
 * probe in BasicOS with default NAT (10.0.2.2 is the host address).
 * The host sends exactly 64 datagrams while the guest delays reading. */
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
int main(void){
 int fd=socket(AF_INET,SOCK_DGRAM,0);
 struct sockaddr_in dst={.sin_family=AF_INET,.sin_port=htons(39184)};
 if(fd<0||inet_pton(AF_INET,"10.0.2.2",&dst.sin_addr)!=1||
    connect(fd,(struct sockaddr*)&dst,sizeof(dst))<0){perror("connect");return 1;}
 const char token[]="BASICOS_RX_RING_PROBE";
 if(send(fd,token,sizeof(token)-1,0)!=(ssize_t)sizeof(token)-1){perror("send");return 2;}
 struct timespec pause={.tv_sec=0,.tv_nsec=400000000};nanosleep(&pause,NULL);
 unsigned count=0,dup=0,bad=0;uint64_t seen=0;
 for(unsigned attempts=0;attempts<128&&count<64;attempts++){
    struct pollfd p={.fd=fd,.events=POLLIN};
    int rc=poll(&p,1,attempts==0?2000:150);
    if(rc<=0)break;
    unsigned char data[8]={0};ssize_t n=recv(fd,data,sizeof(data),MSG_DONTWAIT);
    if(n<0&&errno==EAGAIN)continue;
    if(n!=1||data[0]>=64){bad++;continue;}
    uint64_t bit=UINT64_C(1)<<data[0];if(seen&bit)dup++;else{seen|=bit;count++;}
 }
 close(fd);
 printf("E1000_RX_BURST received=%u/64 duplicate=%u bad=%u\n",count,dup,bad);
 return count==64&&!dup&&!bad?0:3;
}

