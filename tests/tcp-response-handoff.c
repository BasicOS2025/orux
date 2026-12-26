/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
static atomic_int job,done,ready;
static atomic_bool stop;
static uint64_t result;
static void *busy(void *data){
 volatile uint64_t v=(uintptr_t)data+1;
 while(!atomic_load_explicit(&stop,memory_order_relaxed))
  for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;
 return NULL;
}
static void *verify_peer(void *unused){
 (void)unused;atomic_store(&ready,1);
 while(!atomic_load_explicit(&job,memory_order_acquire))syscall(SYS_futex,&job,FUTEX_WAIT_PRIVATE,0,NULL,0,0);
 volatile uint64_t hash=UINT64_C(0x123456789abcdef0);
 for(unsigned i=0;i<500000;i++)hash=hash*UINT64_C(6364136223846793005)+1;
 result=hash;atomic_store_explicit(&done,1,memory_order_release);
 syscall(SYS_futex,&done,FUTEX_WAKE_PRIVATE,1,0,0,0);
 return NULL;
}
static int worker(void){
 pthread_t peer,ids[8];if(pthread_create(&peer,NULL,verify_peer,NULL))return 1;
 for(unsigned i=0;i<8;i++)if(pthread_create(&ids[i],NULL,busy,(void*)(uintptr_t)i))return 2;
 while(!atomic_load(&ready))sched_yield();
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 3;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38171),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&a,sizeof a)||send(fd,"X",1,0)!=1)return 4;
 unsigned char buf[4096];size_t used=0;
 while(used<sizeof buf){ssize_t n=recv(fd,buf+used,sizeof(buf)-used,0);if(n<=0)return 5;used+=(size_t)n;}
 for(unsigned i=0;i<sizeof buf;i++)if(buf[i]!=(unsigned char)(i*17+9))return 6;
 puts("TCP_HANDOFF_RECORD_OK");
 atomic_store_explicit(&job,1,memory_order_release);
 long woke=syscall(SYS_futex,&job,FUTEX_WAKE_PRIVATE,1,0,0,0);
 if(woke!=1)return 7;
 while(!atomic_load_explicit(&done,memory_order_acquire))syscall(SYS_futex,&done,FUTEX_WAIT_PRIVATE,0,NULL,0,0);
 puts("TCP_HANDOFF_VERIFIER_READY");
 if(send(fd,&result,sizeof result,0)!=sizeof result)return 8;
 atomic_store_explicit(&stop,true,memory_order_relaxed);
 pthread_join(peer,NULL);for(unsigned i=0;i<8;i++)pthread_join(ids[i],NULL);
 close(fd);return 0;
}
int main(int argc,char**argv){
 (void)argv;setvbuf(stdout,NULL,_IONBF,0);
 if(argc>1)return worker();
 pid_t p=fork();if(p<0)return 9;if(!p){execl("/apps/net-priority.elf","net-priority.elf","worker",NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 10;
 puts("NET_PRIORITY_FIXTURE_OK");return 0;
}
