/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/epoll.h>
#include <sys/wait.h>
#include <unistd.h>
enum { ROWS=40 };
static int check(int ep,uint64_t value){
    struct epoll_event e;
    int n=epoll_wait(ep,&e,1,0);
    return n==1&&(e.events&EPOLLIN)&&e.data.u64==value;
}
int main(void){
    int pipefd[2],ep[ROWS];
    if(pipe(pipefd))return 1;
    for(unsigned i=0;i<ROWS;i++){
        ep[i]=epoll_create1(EPOLL_CLOEXEC);if(ep[i]<0)return 2;
        struct epoll_event e={.events=EPOLLIN,.data.u64=UINT64_C(0x12340000)+i};
        if(epoll_ctl(ep[i],EPOLL_CTL_ADD,pipefd[0],&e))return 3;
    }
    if(write(pipefd[1],"x",1)!=1)return 4;
    for(unsigned i=0;i<ROWS;i++)if(!check(ep[i],UINT64_C(0x12340000)+i))return 5;
    int alias=dup(ep[0]);if(alias<0||!check(alias,UINT64_C(0x12340000)))return 6;
    pid_t p=fork();if(p<0)return 7;
    if(!p)_exit(check(ep[ROWS-1],UINT64_C(0x12340000)+ROWS-1)?0:8);
    int status;if(waitpid(p,&status,0)!=p||!WIFEXITED(status)||WEXITSTATUS(status))return 9;
    close(alias);
    for(unsigned i=0;i<ROWS;i+=2){close(ep[i]);ep[i]=-1;}
    for(unsigned i=0;i<ROWS;i+=2){
        ep[i]=epoll_create1(EPOLL_CLOEXEC);if(ep[i]<0)return 10;
        struct epoll_event e={.events=EPOLLIN,.data.u64=UINT64_C(0x56780000)+i};
        if(epoll_ctl(ep[i],EPOLL_CTL_ADD,pipefd[0],&e)||!check(ep[i],UINT64_C(0x56780000)+i))return 11;
    }
    if(epoll_ctl(ep[0],EPOLL_CTL_DEL,pipefd[0],NULL))return 12;
    struct epoll_event e;
    if(epoll_wait(ep[0],&e,1,0)!=0)return 13;
    close(pipefd[0]);close(pipefd[1]);
    for(unsigned i=0;i<ROWS;i++)close(ep[i]);
    /* Intentionally leave a separate group open: root-exit cleanup must
       return its backing even when the application never closes the FDs. */
    if(pipe(pipefd))return 14;
    for(unsigned i=0;i<4;i++){
        int fd=epoll_create1(0);
        struct epoll_event orphan={.events=EPOLLIN,.data.u64=i};
        if(fd<0||epoll_ctl(fd,EPOLL_CTL_ADD,pipefd[0],&orphan))return 15;
    }
    puts("BASICOS_EPOLL_POOL_FORK_DUP_REUSE_OK");return 0;
}
