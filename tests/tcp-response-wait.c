/* SPDX-License-Identifier: GPL-2.0-only */
#include <arpa/inet.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/epoll.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
static atomic_bool go,stop;
static int output;
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static void *busy(void *data){
 volatile uint64_t v=(uintptr_t)data+1;
 while(!atomic_load_explicit(&stop,memory_order_relaxed))
  for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;
 return NULL;
}
static void *signal_peer(void *unused){
 (void)unused;
 while(!atomic_load_explicit(&go,memory_order_acquire)){}
 if(write(output,"R",1)!=1)return (void*)1;
 return NULL;
}
static int worker(void){
 int p[2];if(pipe(p))return 1;output=p[1];
 int ep=epoll_create1(EPOLL_CLOEXEC);if(ep<0)return 2;
 struct epoll_event event={.events=EPOLLIN|EPOLLET,.data.u64=42};
 if(epoll_ctl(ep,EPOLL_CTL_ADD,p[0],&event))return 3;
 pthread_t peer,b[8];if(pthread_create(&peer,NULL,signal_peer,NULL))return 4;
 for(unsigned i=0;i<8;i++)if(pthread_create(&b[i],NULL,busy,(void*)(uintptr_t)i))return 5;
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 6;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38171),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&a,sizeof a)||send(fd,"X",1,0)!=1)return 7;
 unsigned char buf[4096];size_t used=0;
 while(used<sizeof buf){ssize_t n=recv(fd,buf+used,sizeof(buf)-used,0);if(n<=0)return 8;used+=(size_t)n;}
 for(unsigned i=0;i<sizeof buf;i++)if(buf[i]!=(unsigned char)(i*17+9))return 9;
 atomic_store_explicit(&go,true,memory_order_release);
 puts("TCP_CREDIT_IDLE_WAIT_BEGIN");
 uint64_t began=ms();
 int n=epoll_wait(ep,&event,1,3000);
 uint64_t waited=ms()-began;
 if(n!=1||event.data.u64!=42||!(event.events&EPOLLIN)){printf("TCP_CREDIT_IDLE_WAIT_FAILED n=%d\n",n);return 10;}
 char r;if(read(p[0],&r,1)!=1||r!='R')return 11;
 printf("TCP_CREDIT_IDLE_WAIT_READY elapsed_ms=%llu\n",(unsigned long long)waited);
 volatile uint64_t hash=UINT64_C(0x123456789abcdef0);
 for(unsigned i=0;i<500000;i++)hash=hash*UINT64_C(6364136223846793005)+1;
 uint64_t reply=hash;
 if(send(fd,&reply,sizeof reply,0)!=sizeof reply)return 12;
 atomic_store_explicit(&stop,true,memory_order_relaxed);
 void *result;if(pthread_join(peer,&result)||result)return 13;
 for(unsigned i=0;i<8;i++)pthread_join(b[i],NULL);
 close(fd);close(ep);close(p[0]);close(p[1]);return 0;
}
int main(int argc,char**argv){
 (void)argv;setvbuf(stdout,NULL,_IONBF,0);
 if(argc>1)return worker();
 pid_t p=fork();if(p<0)return 14;if(!p){execl("/apps/net-priority.elf","net-priority.elf","worker",NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 15;
 puts("NET_PRIORITY_FIXTURE_OK");return 0;
}
