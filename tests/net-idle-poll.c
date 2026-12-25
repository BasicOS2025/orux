#define _GNU_SOURCE
#include <sys/socket.h>
#include <sys/epoll.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <errno.h>
#define N 8
static uint64_t ms(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;
    return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;
}
int main(void){
    struct pollfd fds[N+1]={{0}};
    struct sockaddr_in address={.sin_family=AF_INET};
    int ep=epoll_create1(EPOLL_CLOEXEC);
    if(ep<0){perror("epoll_create1");return 1;}
    for(int i=0;i<N;i++){
        fds[i].fd=socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
        fds[i].events=POLLIN;
        if(fds[i].fd<0||bind(fds[i].fd,(struct sockaddr *)&address,sizeof(address))){
            perror("udp socket/bind");return 2;
        }
        struct epoll_event ev={.events=EPOLLIN,.data.u32=(uint32_t)i};
        if(epoll_ctl(ep,EPOLL_CTL_ADD,fds[i].fd,&ev)){perror("epoll_ctl");return 3;}
    }
    int p[2];if(pipe(p)){perror("pipe");return 4;}
    fds[N]=(struct pollfd){.fd=p[0],.events=POLLIN};
    struct epoll_event ev={.events=EPOLLIN,.data.u32=N};
    if(epoll_ctl(ep,EPOLL_CTL_ADD,p[0],&ev)){perror("pipe epoll");return 5;}
    uint64_t start=ms();
    for(unsigned i=0;i<64;i++)if(poll(fds,N+1,0)!=0){perror("poll idle");return 6;}
    uint64_t poll_elapsed=ms()-start;
    struct epoll_event out[N+1];
    start=ms();
    for(unsigned i=0;i<64;i++)if(epoll_wait(ep,out,N+1,0)!=0){perror("epoll idle");return 7;}
    uint64_t epoll_elapsed=ms()-start;
    start=ms();if(poll(fds,N+1,30)!=0)return 8;
    uint64_t waited=ms()-start;
    if(waited<29||waited>5000)return 9;
    if(write(p[1],"P",1)!=1||poll(fds,N+1,0)!=1||!(fds[N].revents&POLLIN))return 10;
    if(epoll_wait(ep,out,N+1,0)!=1||out[0].data.u32!=N||!(out[0].events&EPOLLIN))return 11;
    char ch;if(read(p[0],&ch,1)!=1||ch!='P'||poll(fds,N+1,0)!=0||epoll_wait(ep,out,N+1,0)!=0)return 12;
    for(int i=0;i<N;i++)close(fds[i].fd);
    close(p[0]);close(p[1]);close(ep);
    printf("NET_IDLE_POLL_OK 8 sockets x64 poll_ms=%llu epoll_ms=%llu waited_ms=%llu\n",
           (unsigned long long)poll_elapsed,(unsigned long long)epoll_elapsed,(unsigned long long)waited);
    return 0;
}

