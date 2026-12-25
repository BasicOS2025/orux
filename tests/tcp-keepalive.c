/* SPDX-License-Identifier: GPL-2.0-only */
/* Native integration: a controlled loopback host accepts TCP over VM NAT.
   The caller verifies actual probe/ACK markers from the guest wire layer. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <poll.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
static int get(int fd,int lev,int name){
    int v=-1;socklen_t n=sizeof(v);
    if(getsockopt(fd,lev,name,&v,&n)||n!=sizeof(v))return -1;
    return v;
}
static int set(int fd,int lev,int name,int v){return setsockopt(fd,lev,name,&v,sizeof(v));}
int main(void){
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,IPPROTO_TCP);
    if(fd<0)return 1;
    if(get(fd,SOL_SOCKET,SO_KEEPALIVE)!=0||get(fd,IPPROTO_TCP,TCP_KEEPIDLE)!=7200||
       get(fd,IPPROTO_TCP,TCP_KEEPINTVL)!=75||get(fd,IPPROTO_TCP,TCP_KEEPCNT)!=9)return 2;
    errno=0;if(set(fd,IPPROTO_TCP,TCP_KEEPIDLE,0)!=-1||errno!=EINVAL)return 3;
    if(set(fd,IPPROTO_TCP,TCP_KEEPIDLE,1)||set(fd,IPPROTO_TCP,TCP_KEEPINTVL,1)||
       set(fd,IPPROTO_TCP,TCP_KEEPCNT,3)||set(fd,SOL_SOCKET,SO_KEEPALIVE,1))return 4;
    if(get(fd,SOL_SOCKET,SO_KEEPALIVE)!=1||get(fd,IPPROTO_TCP,TCP_KEEPIDLE)!=1||
       get(fd,IPPROTO_TCP,TCP_KEEPINTVL)!=1||get(fd,IPPROTO_TCP,TCP_KEEPCNT)!=3)return 5;
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(39183)};
    if(inet_pton(AF_INET,"10.0.2.2",&addr.sin_addr)!=1)return 6;
    int rc=connect(fd,(struct sockaddr*)&addr,sizeof(addr));
    if(rc&&errno!=EINPROGRESS){perror("connect");return 7;}
    struct pollfd q={.fd=fd,.events=POLLOUT};
    if(poll(&q,1,5000)<=0||get(fd,SOL_SOCKET,SO_ERROR)!=0)return 8;
    q.events=POLLIN;q.revents=0;
    if(poll(&q,1,3500)!=0||get(fd,SOL_SOCKET,SO_ERROR)!=0)return 9;
    if(send(fd,"P",1,0)!=1)return 10;
    q.revents=0;if(poll(&q,1,5000)<=0)return 11;
    char b=0;if(recv(fd,&b,1,0)!=1||b!='R')return 12;
    if(set(fd,SOL_SOCKET,SO_KEEPALIVE,0)||get(fd,SOL_SOCKET,SO_KEEPALIVE)!=0)return 13;
    close(fd);puts("TCP_KEEPALIVE_NATIVE_OK");return 0;
}
