/* Functional test of ordinary nonblocking stream lifecycle. Test fixture only. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>
enum { N=8, ROUNDS=3 };
static int fail(const char *stage,int r,int i,int value) {
    printf("LIFECYCLE_FAIL stage=%s round=%d slot=%d result=%d errno=%d\n",stage,r,i,value,errno);
    return 1;
}
int main(int argc,char **argv) {
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38199)};
    if(inet_pton(AF_INET,argc>1?argv[1]:"10.0.2.2",&a.sin_addr)!=1)return 2;
    for(int round=0;round<ROUNDS;round++){
        int ep=epoll_create1(EPOLL_CLOEXEC), f[N], done[N]={0},count=0;
        if(ep<0)return fail("epoll_create",round,0,ep);
        for(int i=0;i<N;i++){
            f[i]=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
            if(f[i]<0)return fail("socket",round,i,f[i]);
            int rc=connect(f[i],(void*)&a,sizeof a);
            if(rc&&errno!=EINPROGRESS)return fail("connect",round,i,rc);
            struct epoll_event ev={.events=EPOLLOUT,.data.u32=(unsigned)i};
            if(epoll_ctl(ep,EPOLL_CTL_ADD,f[i],&ev))return fail("epoll_add",round,i,-1);
        }
        for(int iter=0;count<N&&iter<64;iter++){
            struct epoll_event ev[N];int n=epoll_wait(ep,ev,N,5000);
            if(n<=0)return fail("epoll_wait",round,count,n);
            for(int j=0;j<n;j++){
                unsigned i=ev[j].data.u32;
                if(i>=N)return fail("event_identity",round,i,ev[j].events);
                if(done[i])continue;
                int e=-1;socklen_t l=sizeof e;
                if(getsockopt(f[i],SOL_SOCKET,SO_ERROR,&e,&l)||e||!(ev[j].events&EPOLLOUT))
                    return fail("so_error",round,i,e);
                struct sockaddr_in peer={0};l=sizeof peer;
                if(getpeername(f[i],(void*)&peer,&l)||peer.sin_port!=a.sin_port||peer.sin_addr.s_addr!=a.sin_addr.s_addr)
                    return fail("peer",round,i,-1);
                struct sockaddr_in local={0};l=sizeof local;
                if(getsockname(f[i],(void*)&local,&l)||!local.sin_port||!local.sin_addr.s_addr)
                    return fail("local",round,i,-1);
                unsigned char b=(unsigned char)(round*N+i),reply=255;
                if(send(f[i],&b,1,0)!=1)return fail("send",round,i,-1);
                struct pollfd p={.fd=f[i],.events=POLLIN};int rc=poll(&p,1,5000);
                if(rc!=1||!(p.revents&POLLIN))return fail("read_ready",round,i,rc);
                if(recv(f[i],&reply,1,0)!=1||reply!=(unsigned char)(b^0x55))return fail("recv",round,i,reply);
                if(epoll_ctl(ep,EPOLL_CTL_DEL,f[i],0))return fail("epoll_del",round,i,-1);
                int alias=dup(f[i]);if(alias<0||close(f[i]))return fail("dup_close",round,i,alias);
                l=sizeof peer;if(getpeername(alias,(void*)&peer,&l))return fail("alias_peer",round,i,-1);
                close(alias);done[i]=1;count++;
            }
        }
        if(count!=N)return fail("count",round,count,0);
        close(ep);printf("LIFECYCLE_ROUND_OK round=%d count=%d\n",round,count);
    }
    puts("LIFECYCLE_OK connections=24");return 0;
}
