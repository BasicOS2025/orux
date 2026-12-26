/* SPDX-License-Identifier: GPL-2.0-only */
#include <arpa/inet.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static uint64_t ms(void){
 struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;
 return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 1;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38165),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&a,sizeof a))return 2;
 if(send(fd,"X",1,0)!=1)return 3;
 puts("TCP_BACKGROUND_IDLE_BEGIN");
 uint64_t start=ms();if(start==UINT64_MAX)return 4;
 /* Deliberately no socket operations for eight real guest seconds. */
 while(ms()-start<8000)for(volatile unsigned i=0;i<10000;i++){}
 puts("TCP_BACKGROUND_IDLE_END");
 char buf[4];int used=0;
 while(used<4){
  ssize_t n=recv(fd,buf+used,4-used,0);
  if(n<=0)return 5;
  used+=(int)n;
 }
 if(memcmp(buf,"DATA",4)||recv(fd,buf,1,0)!=0)return 6;
 close(fd);puts("TCP_BACKGROUND_DATA_AND_EOF_OK");return 0;
}
