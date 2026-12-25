/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

enum { SOCKETS=40, BASE_PORT=26100 };
static int check(int fd,int type,unsigned port){
    struct sockaddr_in a={0};socklen_t n=sizeof(a);
    int result=0;socklen_t rn=sizeof(result);
    return getsockname(fd,(struct sockaddr *)&a,&n)==0&&
        n==sizeof(a)&&a.sin_family==AF_INET&&ntohs(a.sin_port)==port&&
        getsockopt(fd,SOL_SOCKET,SO_TYPE,&result,&rn)==0&&result==type;
}
static int create(unsigned i){
    int type=i%2?SOCK_STREAM:SOCK_DGRAM;
    int fd=socket(AF_INET,type|SOCK_CLOEXEC,0);
    if(fd<0)return -1;
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(BASE_PORT+i)};
    if(bind(fd,(struct sockaddr *)&a,sizeof(a))||!check(fd,type,BASE_PORT+i)){
        close(fd);return -1;
    }
    return fd;
}
int main(int argc,char **argv){
    if(argc>1&&!strcmp(argv[1],"udp")){
        int fd=socket(AF_INET,SOCK_DGRAM,0);
        if(fd<0)return 30;
        struct timeval tv={.tv_sec=3};
        if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv)))return 31;
        struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(48219)};
        if(inet_pton(AF_INET,"10.0.2.2",&a.sin_addr)!=1)return 32;
        static const char payload[]="BASICOS_INET_POOL_UDP";
        char reply[sizeof(payload)]={0};
        if(sendto(fd,payload,sizeof(payload),0,(struct sockaddr *)&a,sizeof(a))!=(ssize_t)sizeof(payload))return 33;
        if(recvfrom(fd,reply,sizeof(reply),0,NULL,NULL)!=(ssize_t)sizeof(reply)||memcmp(payload,reply,sizeof(reply)))return 34;
        close(fd);puts("BASICOS_INET_POOL_UDP_OK");return 0;
    }
    if(argc>1&&!strcmp(argv[1],"tcp")){
        int fd=socket(AF_INET,SOCK_STREAM,0);
        if(fd<0)return 40;
        struct timeval tv={.tv_sec=4};
        if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv)))return 41;
        struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(48220)};
        if(inet_pton(AF_INET,"10.0.2.2",&a.sin_addr)!=1||connect(fd,(struct sockaddr *)&a,sizeof(a)))return 42;
        static const char request[]="GET /cache HTTP/1.0\r\nHost: 10.0.2.2\r\n\r\n";
        static const char expected[]="HTTP/1.0 200 OK\r\nContent-Length: 17\r\n\r\nBASICOS_TCP_OK!!!";
        size_t sent=0,received=0;char reply[sizeof(expected)-1];
        while(sent<sizeof(request)-1){
            ssize_t n=send(fd,request+sent,sizeof(request)-1-sent,0);
            if(n<=0)return 43;
            sent+=(size_t)n;
        }
        while(received<sizeof(reply)){
            ssize_t n=recv(fd,reply+received,sizeof(reply)-received,0);
            if(n<=0)return 44;
            received+=(size_t)n;
        }
        if(memcmp(reply,expected,sizeof(reply)))return 45;
        close(fd);puts("BASICOS_INET_POOL_TCP_HTTP_OK");return 0;
    }
    if(argc>1&&!strcmp(argv[1],"fallback")){
        int a=create(0),b=create(1);
        if(a<0||b<0)return 50;
        errno=0;int c=socket(AF_INET,SOCK_DGRAM,0);
        if(c!=-1||errno!=ENOMEM)return 51;
        if(close(a))return 52;
        c=create(0);if(c<0)return 53;
        if(close(b)||close(c))return 54;
        puts("BASICOS_INET_POOL_LOW_RAM_OK");return 0;
    }
    int fd[SOCKETS];
    for(unsigned i=0;i<SOCKETS;i++)if((fd[i]=create(i))<0)return 1;
    int alias=dup(fd[0]);if(alias<0)return 2;
    if(close(fd[0])||!check(alias,SOCK_DGRAM,BASE_PORT))return 3;
    pid_t child=fork();if(child<0)return 4;
    if(!child)_exit(check(alias,SOCK_DGRAM,BASE_PORT)&&check(fd[SOCKETS-1],SOCK_STREAM,BASE_PORT+SOCKETS-1)?0:5);
    int status=0;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status))return 6;
    close(alias);fd[0]=create(0);if(fd[0]<0)return 7;
    for(unsigned i=0;i<SOCKETS;i+=2){if(close(fd[i]))return 8;fd[i]=create(i);if(fd[i]<0)return 9;}
    for(unsigned i=0;i<SOCKETS;i++)if(!check(fd[i],i%2?SOCK_STREAM:SOCK_DGRAM,BASE_PORT+i))return 10;
    /* Deliberately leave eight sockets open and prove root cleanup on a
       second invocation that binds the exact same ports. */
    for(unsigned i=8;i<SOCKETS;i++)if(close(fd[i]))return 11;
    puts("BASICOS_INET_POOL_FORK_DUP_REUSE_OK");return 0;
}
