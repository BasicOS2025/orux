/* SPDX-License-Identifier: GPL-2.0-only */
/* Real TCP input -> same-process eventfd notification -> worker compute ->
 * actual TCP reply. No private data, no packet capture. */
#include <arpa/inet.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifndef TEST_APP
#define TEST_APP "/apps/net-eventfd.elf"
#endif
#ifdef TEST_EVENTFD_MULTI
#define EXPECTED_WAKE 2u
#else
#define EXPECTED_WAKE 1u
#endif
#ifdef TEST_EVENTFD_SEMAPHORE
#define WAKE_FLAGS (EFD_CLOEXEC|EFD_SEMAPHORE)
#else
#define WAKE_FLAGS EFD_CLOEXEC
#endif
static atomic_bool stop;
static atomic_uint ready;
static int wakefd,donefd;
static uint64_t result;
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static void *busy(void *data){
 volatile uint64_t v=(uintptr_t)data+1;
 atomic_fetch_add_explicit(&ready,1,memory_order_release);
 while(!atomic_load_explicit(&stop,memory_order_relaxed))
  for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;
 return NULL;
}
static void *verify(void *unused){
 (void)unused;atomic_fetch_add_explicit(&ready,1,memory_order_release);
 uint64_t x;if(read(wakefd,&x,8)!=8||x!=EXPECTED_WAKE)return (void*)1;
 uint64_t before=ms();volatile uint64_t v=UINT64_C(0x123456789abcdef0);
 for(unsigned i=0;i<500000;i++)v=v*UINT64_C(6364136223846793005)+1;
 result=v;printf("EVENTFD_WORKER_HASH ms=%llu hash=%016llx\n",(unsigned long long)(ms()-before),(unsigned long long)result);
 x=1;return write(donefd,&x,8)==8?NULL:(void*)2;
}
static int worker(void){
 wakefd=eventfd(0,WAKE_FLAGS);donefd=eventfd(0,EFD_CLOEXEC);if(wakefd<0||donefd<0)return 2;
 pthread_t ids[8],verifier;for(unsigned i=0;i<8;i++)if(pthread_create(&ids[i],NULL,busy,(void*)(uintptr_t)i))return 3;
 if(pthread_create(&verifier,NULL,verify,NULL))return 4;
 while(atomic_load_explicit(&ready,memory_order_acquire)!=9)usleep(1000);
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 5;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38183),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&a,sizeof a)||send(fd,"X",1,0)!=1)return 6;
 unsigned char buf[4096];size_t used=0;while(used<sizeof buf){ssize_t n=recv(fd,buf+used,sizeof(buf)-used,0);if(n<=0)return 7;used+=(size_t)n;}
 for(unsigned i=0;i<sizeof buf;i++)if(buf[i]!=(unsigned char)(i*17+9))return 8;
 uint64_t x=1,before=ms();
#ifdef TEST_EVENTFD_ZERO
 uint64_t zero=0;if(write(wakefd,&zero,8)!=8)return 18;
#endif
 if(write(wakefd,&x,8)!=8)return 9;
#ifdef TEST_EVENTFD_MULTI
 if(write(wakefd,&x,8)!=8)return 19;
#endif
 if(read(donefd,&x,8)!=8||x!=1)return 10;
 printf("EVENTFD_HANDOFF_OK gap_ms=%llu\n",(unsigned long long)(ms()-before));
 if(send(fd,&result,8,0)!=8)return 11;
 close(fd);void *status=NULL;if(pthread_join(verifier,&status)||status)return 12;
 atomic_store_explicit(&stop,true,memory_order_relaxed);for(unsigned i=0;i<8;i++)pthread_join(ids[i],NULL);
 close(wakefd);close(donefd);return 0;
}
int main(int argc,char**argv){
 (void)argv;setvbuf(stdout,NULL,_IONBF,0);if(argc>1)return worker();
 pid_t p=fork();if(p<0)return 13;if(!p){execl(TEST_APP,"net-eventfd.elf","worker",NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 14;puts("NET_EVENTFD_FIXTURE_OK");return 0;
}
