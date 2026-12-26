/* SPDX-License-Identifier: GPL-2.0-only */
#include <arpa/inet.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static uint64_t ms(void){
 struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;
 return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);
 struct sockaddr_in l={.sin_family=AF_INET,.sin_port=htons(45481)};
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38165),.sin_addr.s_addr=htonl(0x0a000202)};
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0||bind(fd,(struct sockaddr*)&l,sizeof l))return 1;
 if(connect(fd,(struct sockaddr*)&a,sizeof a))return 2;
 if(send(fd,"X",1,0)!=1)return 3;
 char r;if(recv(fd,&r,1,0)!=1||r!='R')return 4;
 if(close(fd))return 5;
 puts("TCP_BACKGROUND_IDLE_BEGIN");
 int test=socket(AF_INET,SOCK_STREAM,0);if(test<0)return 6;
 errno=0;if(bind(test,(struct sockaddr*)&l,sizeof l)!=-1||errno!=EADDRINUSE)return 7;
 puts("TCP_CLOSING_PORT_RESERVED_OK");
 uint64_t start=ms();if(start==UINT64_MAX)return 8;
 while(ms()-start<61000)for(volatile unsigned i=0;i<10000;i++){}
 if(bind(test,(struct sockaddr*)&l,sizeof l))return 9;
 close(test);puts("TCP_BACKGROUND_IDLE_END");puts("TCP_ACTIVE_CLOSE_GUEST_OK");return 0;
}
