/* SPDX-License-Identifier: GPL-2.0-only */
/* Inherited eventfd: real data crosses a process boundary but scheduling
 * credit must not. Test-only synthetic input/output, no packet trace. */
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
static atomic_bool stop;
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static void *busy(void *data){volatile uint64_t v=(uintptr_t)data+1;while(!atomic_load_explicit(&stop,memory_order_relaxed))for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;return NULL;}
static int verifier(int wake,int fd){pthread_t ids[8];for(unsigned i=0;i<8;i++)if(pthread_create(&ids[i],NULL,busy,(void*)(uintptr_t)i))return 1;if(write(fd,"R",1)!=1)return 2;uint64_t x;if(read(wake,&x,8)!=8||x!=1)return 3;uint64_t before=ms();volatile uint64_t v=UINT64_C(0x123456789abcdef0);for(unsigned i=0;i<500000;i++)v=v*UINT64_C(6364136223846793005)+1;uint64_t hash=v;printf("EVENTFD_WORKER_HASH ms=%llu hash=%016llx\n",(unsigned long long)(ms()-before),(unsigned long long)hash);if(write(fd,&hash,8)!=8)return 4;atomic_store_explicit(&stop,true,memory_order_relaxed);for(unsigned i=0;i<8;i++)pthread_join(ids[i],NULL);return 0;}
static int worker(void){int wake=eventfd(0,EFD_CLOEXEC),sv[2];if(wake<0||socketpair(AF_UNIX,SOCK_STREAM,0,sv))return 5;pid_t child=fork();if(child<0)return 6;if(!child){close(sv[0]);_exit(verifier(wake,sv[1]));}close(sv[1]);char ready;if(read(sv[0],&ready,1)!=1||ready!='R')return 7;int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 8;struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38183),.sin_addr.s_addr=htonl(0x0a000202)};if(connect(fd,(struct sockaddr*)&a,sizeof a)||send(fd,"X",1,0)!=1)return 9;unsigned char buf[4096];size_t used=0;while(used<sizeof buf){ssize_t n=recv(fd,buf+used,sizeof(buf)-used,0);if(n<=0)return 10;used+=(size_t)n;}for(unsigned i=0;i<sizeof buf;i++)if(buf[i]!=(unsigned char)(i*17+9))return 11;uint64_t x=1,before=ms(),hash;if(write(wake,&x,8)!=8||read(sv[0],&hash,8)!=8)return 12;printf("EVENTFD_HANDOFF_OK gap_ms=%llu\n",(unsigned long long)(ms()-before));if(send(fd,&hash,8,0)!=8)return 13;close(fd);close(sv[0]);close(wake);int st;if(waitpid(child,&st,0)!=child||!WIFEXITED(st)||WEXITSTATUS(st))return 14;return 0;}
int main(int argc,char**argv){(void)argv;setvbuf(stdout,NULL,_IONBF,0);if(argc>1)return worker();pid_t p=fork();if(p<0)return 15;if(!p){execl("/apps/net-eventfd-cross.elf","net-eventfd-cross.elf","worker",NULL);_exit(127);}int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 16;puts("NET_EVENTFD_FIXTURE_OK");return 0;}
