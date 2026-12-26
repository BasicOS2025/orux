/* SPDX-License-Identifier: GPL-2.0-only */
/* Deterministic TCP record-to-reply CPU stress; not a TLS implementation. */
#include <arpa/inet.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
static atomic_bool stop;
static void *busy(void *data){
 volatile uint64_t v=(uintptr_t)data+1;
 while(!atomic_load_explicit(&stop,memory_order_relaxed))
  for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;
 return NULL;
}
static int worker(void){
 pthread_t ids[12];
 for(unsigned i=0;i<12;i++)if(pthread_create(&ids[i],NULL,busy,(void*)(uintptr_t)i))return 1;
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 2;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38171),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&a,sizeof a)||send(fd,"X",1,0)!=1)return 3;
 unsigned char buf[4097];size_t used=0;
 while(used<sizeof buf){ssize_t n=recv(fd,buf+used,used<4096?4096-used:1,0);if(n<=0)return 4;used+=(size_t)n;}
 for(unsigned i=0;i<sizeof buf;i++)if(buf[i]!=(unsigned char)(i*17+9))return 5;
 puts("NET_PRIORITY_RECORD_OK");
 volatile uint64_t v=UINT64_C(0x123456789abcdef0);
 for(unsigned i=0;i<500000;i++)v=v*UINT64_C(6364136223846793005)+1;
 uint64_t hash=v;
 if(send(fd,&hash,sizeof hash,0)!=sizeof hash)return 6;
 puts("NET_PRIORITY_REPLY_SENT");
 atomic_store_explicit(&stop,true,memory_order_relaxed);
 for(unsigned i=0;i<12;i++)pthread_join(ids[i],NULL);
 close(fd);return 0;
}
int main(int argc,char**argv){
 (void)argv;setvbuf(stdout,NULL,_IONBF,0);
 if(argc>1)return worker();
 pid_t p=fork();if(p<0)return 7;if(!p){execl("/apps/net-priority.elf","net-priority.elf","worker",NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 8;
 puts("NET_PRIORITY_FIXTURE_OK");return 0;
}
