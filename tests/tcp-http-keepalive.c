/* SPDX-License-Identifier: GPL-2.0-only */
/* Diagnostic against the repository's local deterministic HTTP fixture:
 * two responses on one real nonblocking TCP socket, above the receive window. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
static int waitio(int fd,short events){
 struct pollfd p={fd,events,0};int r;
 do r=poll(&p,1,10000);while(r<0&&errno==EINTR);
 return r==1&&(p.revents&(events|POLLERR|POLLHUP));
}
static int request(int fd,const char*path,size_t want,uint32_t expected){
 char line[180],header[4096];int l=snprintf(line,sizeof line,"GET %s HTTP/1.1\r\nHost: 10.0.2.2:39185\r\nConnection: keep-alive\r\n\r\n",path);
 if(l<=0||(size_t)l>=sizeof line)return 1;
 for(size_t sent=0;sent<(size_t)l;){ssize_t n=send(fd,line+sent,l-sent,MSG_NOSIGNAL);
  if(n>0){sent+=n;continue;}if(n<0&&(errno==EAGAIN||errno==EINTR)&&waitio(fd,POLLOUT))continue;return 2;}
 size_t head=0,body=0;int parsed=0;uint32_t hash=2166136261u;
 while(body<want){
  unsigned char chunk[4096];struct iovec iov[2]={{chunk,257},{chunk+257,sizeof chunk-257}};
  struct msghdr msg={.msg_iov=iov,.msg_iovlen=2};ssize_t n=recvmsg(fd,&msg,MSG_DONTWAIT);
  if(n<0&&(errno==EAGAIN||errno==EINTR)&&waitio(fd,POLLIN))continue;
  if(n<=0)return 3;
  for(ssize_t i=0;i<n;i++){
   if(!parsed){
    if(head>=sizeof header-1)return 4;
    header[head++]=(char)chunk[i];header[head]=0;
    if(head>=4&&!memcmp(header+head-4,"\r\n\r\n",4)){
     char *length=strstr(header,"Content-Length: ");
     if(strncmp(header,"HTTP/1.1 200",12)||!length||strtoul(length+16,NULL,10)!=want)return 5;
     parsed=1;
    }
   }else{
    if(body>=want)return 6;
    hash=(hash^chunk[i])*16777619u;++body;
   }
  }
 }
 if(hash!=expected){fprintf(stderr,"bad hash %s %08x expected %08x\n",path,hash,expected);return 7;}
 printf("NATIVE_TCP_HTTP_BODY_OK %s %zu %08x\n",path,body,hash);return 0;
}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);
 int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);if(fd<0)return 1;
 struct sockaddr_in peer={.sin_family=AF_INET,.sin_port=htons(39185),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&peer,sizeof peer)&&errno!=EINPROGRESS)return 2;
 if(!waitio(fd,POLLOUT))return 3;
 int err=-1;socklen_t len=sizeof err;if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len)||err)return 4;
 int a=request(fd,"/payload.bin",65536,0x7bf49dc5u);if(a)return 10+a;
 int b=request(fd,"/probe.webm",77186,0xb798051fu);if(b)return 20+b;
 close(fd);puts("NATIVE_TCP_HTTP_KEEPALIVE_2_BODIES_OK");return 0;
}
