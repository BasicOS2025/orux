/* SPDX-License-Identifier: GPL-2.0-only */
/* Real BasicOS Linux-ABI network test against a disposable loopback echo. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
enum { UDP_ROUNDS=128,UDP_BYTES=1024,TCP_ROUNDS=64,TCP_BYTES=4096 };
static uint8_t bytes[TCP_BYTES],reply[TCP_BYTES];
static void pattern(unsigned round,size_t length){
    for(size_t i=0;i<length;i++)bytes[i]=(uint8_t)(round*31+i*17+(i>>8));
}
static int connect_local(int type,unsigned port){
    int fd=socket(AF_INET,type,0);if(fd<0)return -1;
    struct timeval tv={.tv_sec=5};
    if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv))||
       setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof(tv))){close(fd);return -1;}
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(port)};
    if(inet_pton(AF_INET,"10.0.2.2",&addr.sin_addr)!=1||
       connect(fd,(struct sockaddr *)&addr,sizeof(addr))){close(fd);return -1;}
    return fd;
}
int main(void){
    int fd=connect_local(SOCK_DGRAM,48219);if(fd<0){perror("UDP connect");return 1;}
    for(unsigned r=0;r<UDP_ROUNDS;r++){
        pattern(r,UDP_BYTES);
        if(send(fd,bytes,UDP_BYTES,0)!=UDP_BYTES){perror("UDP send");return 2;}
        if(recv(fd,reply,UDP_BYTES,0)!=UDP_BYTES){perror("UDP recv");return 3;}
        if(memcmp(bytes,reply,UDP_BYTES))return 4;
    }
    close(fd);
    printf("BASICOS_PCNET_UDP_OK rounds=%u bytes=%u\n",UDP_ROUNDS,UDP_ROUNDS*UDP_BYTES);
    fd=connect_local(SOCK_STREAM,48220);if(fd<0){perror("TCP connect");return 5;}
    for(unsigned r=0;r<TCP_ROUNDS;r++){
        pattern(r,TCP_BYTES);
        size_t off=0;
        while(off<TCP_BYTES){ssize_t n=send(fd,bytes+off,TCP_BYTES-off,0);if(n<=0){perror("TCP send");return 6;}off+=(size_t)n;}
        off=0;
        while(off<TCP_BYTES){ssize_t n=recv(fd,reply+off,TCP_BYTES-off,0);if(n<=0){perror("TCP recv");return 7;}off+=(size_t)n;}
        if(memcmp(bytes,reply,TCP_BYTES))return 8;
    }
    close(fd);
    printf("BASICOS_PCNET_TCP_OK rounds=%u bytes=%u\n",TCP_ROUNDS,TCP_ROUNDS*TCP_BYTES);
    return 0;
}
