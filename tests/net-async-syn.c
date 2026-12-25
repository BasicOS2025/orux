#define _GNU_SOURCE
#include <sys/socket.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
static uint64_t ms(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;
    return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;
}
int main(void){
    struct addrinfo hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM},*ai=NULL;
    int rc=getaddrinfo("www.google.com","443",&hints,&ai);
    if(rc||!ai){fprintf(stderr,"dns failed %d\n",rc);return 1;}
    struct sockaddr_in destination=*(struct sockaddr_in *)ai->ai_addr;
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if(fd<0){perror("socket");return 2;}
    uint64_t start=ms();
    rc=connect(fd,(struct sockaddr *)&destination,sizeof(destination));
    uint64_t start_ms=ms()-start;
    if(rc!=-1||errno!=EINPROGRESS){fprintf(stderr,"expected real EINPROGRESS: rc=%d errno=%d\n",rc,errno);return 3;}
    struct sockaddr_in peer={0};socklen_t len=sizeof(peer);
    if(getpeername(fd,(struct sockaddr *)&peer,&len)!=-1||errno!=ENOTCONN)return 4;
    struct pollfd p={.fd=fd,.events=POLLOUT};
    if(poll(&p,1,10000)!=1){perror("poll connect");return 5;}
    int error=-1;len=sizeof(error);
    if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&len)||error||!(p.revents&POLLOUT)||(p.revents&POLLERR)){
        fprintf(stderr,"connect result revents=%d so_error=%d\n",p.revents,error);return 6;
    }
    len=sizeof(peer);
    if(getpeername(fd,(struct sockaddr *)&peer,&len)||len!=sizeof(peer)||
       peer.sin_family!=AF_INET||peer.sin_addr.s_addr!=destination.sin_addr.s_addr||peer.sin_port!=destination.sin_port)return 7;
    if(connect(fd,(struct sockaddr *)&destination,sizeof(destination))!=-1||errno!=EISCONN)return 8;
    printf("NET_ASYNC_SYN_OK connect_return_ms=%llu handshake_ms=%llu peer_verified\n",
           (unsigned long long)start_ms,(unsigned long long)(ms()-start));
    close(fd);freeaddrinfo(ai);return 0;
}

