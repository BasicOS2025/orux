/* SPDX-License-Identifier: GPL-2.0-only */
#include <arpa/inet.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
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
static int verifier(int fd){
 pthread_t ids[8];for(unsigned i=0;i<8;i++)if(pthread_create(&ids[i],NULL,busy,(void*)(uintptr_t)i))return 1;
 if(write(fd,"R",1)!=1)return 2;
#ifdef BASICOS_IPC_EXPIRY
 sleep(7);
#endif
 char command;if(read(fd,&command,1)!=1||command!='V')return 3;
 volatile uint64_t v=UINT64_C(0x123456789abcdef0);
 for(unsigned i=0;i<500000;i++)v=v*UINT64_C(6364136223846793005)+1;
 uint64_t hash=v;if(write(fd,&hash,sizeof hash)!=sizeof hash)return 4;
 atomic_store_explicit(&stop,true,memory_order_relaxed);
 for(unsigned i=0;i<8;i++)pthread_join(ids[i],NULL);
 close(fd);return 0;
}
static int worker(void){
 int sv[2];if(socketpair(AF_UNIX,SOCK_STREAM,0,sv))return 5;
 pid_t child=fork();if(child<0)return 6;
 if(!child){close(sv[0]);_exit(verifier(sv[1]));}
 close(sv[1]);
 char ready;if(read(sv[0],&ready,1)!=1||ready!='R')return 7;
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 8;
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38171),.sin_addr.s_addr=htonl(0x0a000202)};
 if(connect(fd,(struct sockaddr*)&a,sizeof a)||send(fd,"X",1,0)!=1)return 9;
 unsigned char buf[4096];size_t used=0;
 while(used<sizeof buf){ssize_t n=recv(fd,buf+used,sizeof(buf)-used,0);if(n<=0)return 10;used+=(size_t)n;}
 for(unsigned i=0;i<sizeof buf;i++)if(buf[i]!=(unsigned char)(i*17+9))return 11;
 puts("TCP_IPC_HANDOFF_RECORD_OK");
 if(write(sv[0],"V",1)!=1)return 12;
 uint64_t result;if(read(sv[0],&result,sizeof result)!=sizeof result)return 13;
 puts("TCP_IPC_HANDOFF_VERIFIER_READY");
 if(send(fd,&result,sizeof result,0)!=sizeof result)return 14;
 close(fd);close(sv[0]);int status;if(waitpid(child,&status,0)!=child||!WIFEXITED(status)||WEXITSTATUS(status))return 15;
 return 0;
}
int main(int argc,char**argv){
 (void)argv;setvbuf(stdout,NULL,_IONBF,0);
 if(argc>1)return worker();
 pid_t p=fork();if(p<0)return 16;if(!p){execl("/apps/net-priority.elf","net-priority.elf","worker",NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 17;
 puts("NET_PRIORITY_FIXTURE_OK");return 0;
}
