/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual TCP readiness versus ordinary eventfd. Deliberately leave one
 * TCP reader continuously ready and require a writer to get a turn. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
static int connect_one(void){
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38187),.sin_addr.s_addr=htonl(0x0a000202)};
    if(fd<0)return -1;
    if(connect(fd,(struct sockaddr*)&a,sizeof a)&&errno!=EINPROGRESS){close(fd);return -1;}
    struct pollfd p={.fd=fd,.events=POLLOUT};
    if(poll(&p,1,10000)!=1){close(fd);return -1;}
    int e=-1;socklen_t len=sizeof e;if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&e,&len)||e){close(fd);return -1;}
    return fd;
}
int main(void){
    int a=connect_one(),b=connect_one(),e=eventfd(0,EFD_CLOEXEC),ep=epoll_create1(EPOLL_CLOEXEC);
    if(a<0||b<0||e<0||ep<0)return 1;
    if(send(a,"R",1,0)!=1||send(b,"W",1,0)!=1)return 2;
    struct pollfd p={.fd=a,.events=POLLIN};if(poll(&p,1,5000)!=1||!(p.revents&POLLIN))return 3;
    uint64_t one=1;if(write(e,&one,8)!=8)return 4;
    struct epoll_event ev={.events=EPOLLIN,.data.u32=1};
    if(epoll_ctl(ep,EPOLL_CTL_ADD,a,&ev))return 5;
    ev=(struct epoll_event){.events=EPOLLOUT,.data.u32=2};if(epoll_ctl(ep,EPOLL_CTL_ADD,b,&ev))return 6;
    ev=(struct epoll_event){.events=EPOLLIN,.data.u32=3};if(epoll_ctl(ep,EPOLL_CTL_ADD,e,&ev))return 7;
    unsigned reader=0,writer_at=0,event=0;
    for(unsigned i=1;i<=10;i++){
        struct epoll_event out[3];int n=epoll_wait(ep,out,3,200);
        if(n<0)return 8;
        for(int j=0;j<n;j++){
            if(out[j].data.u32==1&&out[j].events&EPOLLIN)reader++;
            if(out[j].data.u32==2&&out[j].events&EPOLLOUT&&!writer_at)writer_at=i;
            if(out[j].data.u32==3&&out[j].events&EPOLLIN)event++;
        }
        if(writer_at&&event&&reader)break;
    }
    if(!writer_at||writer_at>5||!event||!reader)return 9;
    char ch=0;if(recv(a,&ch,1,0)!=1||ch!='X')return 10;
    if(send(a,"A",1,0)!=1||send(b,"B",1,0)!=1)return 11;
    if(read(e,&one,8)!=8||one!=1)return 12;
    printf("TCP_EPOLL_FAIR_OK writer_at=%u reader_events=%u eventfd_events=%u\n",writer_at,reader,event);
    close(ep);close(a);close(b);close(e);return 0;
}
