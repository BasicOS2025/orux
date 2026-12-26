/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual Linux ELF: descriptor waits must not consume a busy worker's
 * CPU or lose syscall registers, readiness or absolute timeout. */
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { WORKERS=18, IDLE=8, ITERATIONS=1000000 };
static int idle[IDLE],wake[WORKERS];
static atomic_uint ready;
static uint64_t ms(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static int timed(void){
    int fd=eventfd(0,EFD_CLOEXEC);
    if(fd<0)return 1;
    struct pollfd f={.fd=fd,.events=POLLIN};
    uint64_t start=ms();
    if(poll(&f,1,40)!=0||ms()-start<39||ms()-start>3000)return 2;
    fd_set set;FD_ZERO(&set);FD_SET(fd,&set);
    struct timeval timeout={.tv_usec=40000};
    start=ms();
    if(select(fd+1,&set,NULL,NULL,&timeout)!=0||ms()-start<39||ms()-start>3000||FD_ISSET(fd,&set))return 3;
    int ep=epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ev={.events=EPOLLIN,.data.u64=0x123456789ULL},out;
    if(ep<0||epoll_ctl(ep,EPOLL_CTL_ADD,fd,&ev))return 4;
    start=ms();
    if(epoll_wait(ep,&out,1,40)!=0||ms()-start<39||ms()-start>3000)return 5;
    uint64_t x=1;
    if(write(fd,&x,8)!=8||poll(&f,1,0)!=1||epoll_wait(ep,&out,1,0)!=1||
       out.data.u64!=ev.data.u64||read(fd,&x,8)!=8||x!=1)return 6;
    close(ep);close(fd);
    return 0;
}
static void *waiter(void *arg){
    unsigned i=(uintptr_t)arg;
    int fd=wake[i],ans=0,ep=-1;
    struct pollfd f[IDLE+1]={{0}};
    fd_set set;
    int maxfd=fd;
    FD_ZERO(&set);FD_SET(fd,&set);
    for(unsigned n=0;n<IDLE;n++){
        f[n]=(struct pollfd){.fd=idle[n],.events=POLLIN};
        FD_SET(idle[n],&set);
        if(idle[n]>maxfd)maxfd=idle[n];
    }
    f[IDLE]=(struct pollfd){.fd=fd,.events=POLLIN};
    if(i%3==2){
        ep=epoll_create1(EPOLL_CLOEXEC);
        if(ep<0)return (void*)1;
        for(unsigned n=0;n<=IDLE;n++){
            struct epoll_event ev={.events=EPOLLIN|EPOLLET,.data.u32=n};
            if(epoll_ctl(ep,EPOLL_CTL_ADD,f[n].fd,&ev))return (void*)2;
        }
    }
    atomic_fetch_add_explicit(&ready,1,memory_order_release);
    if(i%3==0){ans=poll(f,IDLE+1,-1);if(ans!=1||!(f[IDLE].revents&POLLIN))return (void*)3;}
    else if(i%3==1){ans=select(maxfd+1,&set,NULL,NULL,NULL);if(ans!=1||!FD_ISSET(fd,&set))return (void*)4;}
    else {struct epoll_event out;if(epoll_wait(ep,&out,1,-1)!=1||out.data.u32!=IDLE)return (void*)5;close(ep);}
    uint64_t val=0;if(read(fd,&val,8)!=8||val!=1)return (void*)6;
    return NULL;
}
static int worker(void){
    int rc=timed();if(rc)return 10+rc;
    for(unsigned n=0;n<IDLE;n++)if((idle[n]=eventfd(0,EFD_CLOEXEC))<0)return 20;
    pthread_attr_t a;pthread_t th[WORKERS];
    if(pthread_attr_init(&a)||pthread_attr_setstacksize(&a,65536))return 21;
    for(unsigned n=0;n<WORKERS;n++){
        wake[n]=eventfd(0,EFD_CLOEXEC);
        if(wake[n]<0||pthread_create(&th[n],&a,waiter,(void*)(uintptr_t)n))return 22;
    }
    pthread_attr_destroy(&a);
    while(atomic_load_explicit(&ready,memory_order_acquire)!=WORKERS)usleep(1000);
    uint64_t start=ms();
    volatile uint64_t hash=UINT64_C(0x123456789abcdef0);
    for(unsigned i=0;i<ITERATIONS;i++)hash=hash*UINT64_C(6364136223846793005)+1;
    uint64_t elapsed=ms()-start;
    printf("POLL_PARK_COMPUTE elapsed_ms=%llu hash=%016llx\n",(unsigned long long)elapsed,(unsigned long long)hash);
    const uint64_t x=1;
    for(unsigned n=0;n<WORKERS;n++)if(write(wake[n],&x,8)!=8)return 23;
    for(unsigned n=0;n<WORKERS;n++){void *p=NULL;if(pthread_join(th[n],&p)||p)return 24;close(wake[n]);}
    for(unsigned n=0;n<IDLE;n++)close(idle[n]);
    puts("POLL_PARK_LOAD_OK");
    return 0;
}
int main(int argc,char**argv){
    (void)argv;setvbuf(stdout,NULL,_IONBF,0);
    if(argc>1)return worker();
    pid_t child=fork();if(child<0)return 30;
    if(!child){execl("/apps/poll-park-load.elf","poll-park-load.elf","worker",NULL);_exit(127);}
    int s;if(waitpid(child,&s,0)!=child||!WIFEXITED(s)||WEXITSTATUS(s))return 31;
    puts("POLL_PARK_FIXTURE_OK");return 0;
}
