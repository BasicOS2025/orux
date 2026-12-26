/* SPDX-License-Identifier: GPL-2.0-only */
#define main unused_foreign_main
#include "wayland-foreign-guest.c"
#undef main
#include <arpa/inet.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/eventfd.h>
static atomic_bool stop;
static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv=PTHREAD_COND_INITIALIZER;
static int phase, ipc_fd;
#ifdef UI_IPC_EVENTFD
static int dispatch_event;
#endif
static uint64_t digest;
static uint64_t time_ms(void){
 struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))exit(91);
 return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static uint64_t work(uint64_t n,unsigned rounds){
 for(unsigned i=0;i<rounds;i++)n=(n^i)*UINT64_C(1099511628211);
 return n;
}
static void *busy(void *data){
 volatile uint64_t v=(uintptr_t)data+1;
 while(!atomic_load_explicit(&stop,memory_order_relaxed))v=work(v,8192);
 return NULL;
}
static int exact_write(int fd,const void *buf,size_t n){
 const char *p=buf;while(n){ssize_t k=write(fd,p,n);if(k<0&&errno==EINTR)continue;
 if(k<=0)return -1;
 p+=k;n-=k;}return 0;
}
static int traffic(void){
 int fd=socket(AF_INET,SOCK_STREAM,0);
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(38185),.sin_addr.s_addr=htonl(0x0a000202)};
 if(fd<0||connect(fd,(struct sockaddr*)&a,sizeof a))return 21;
 uint64_t digest=1;unsigned count=0;unsigned char rec[4096];
 while(count<4096){
  if(exact_write(fd,"R",1))return 22;
  read_exact(fd,rec,sizeof rec);
  if(rec[0]==255)break;
  for(unsigned i=0;i<sizeof rec;i++)if(rec[i]!=(unsigned char)(i*17+9))return 23;
  if(!count)printf("UI_IPC_NET_ACTIVE pid=%d ms=%llu\n",getpid(),(unsigned long long)time_ms());
  digest=work(digest,200000);count++;
 }
 printf("UI_IPC_NET_DONE pid=%d records=%u digest=%llx\n",getpid(),count,(unsigned long long)digest);
 close(fd);return count?0:24;
}
static int renderer(int fd){
 pthread_t load[8];for(unsigned i=0;i<8;i++)if(pthread_create(&load[i],NULL,busy,(void*)(uintptr_t)i))return 31;
 char c;read_exact(fd,&c,1);
 if(c!='P')return 32;
 printf("UI_IPC_RENDER_START ms=%llu\n",(unsigned long long)time_ms());
 uint64_t v=work(UINT64_C(0x123456789abcdef0),500000);
 printf("UI_IPC_RENDER_DONE ms=%llu hash=%llx\n",(unsigned long long)time_ms(),(unsigned long long)v);
 if(exact_write(fd,&v,sizeof v))return 33;
 atomic_store(&stop,true);
 for(unsigned i=0;i<8;i++)if(pthread_join(load[i],NULL))return 34;
 close(fd);return 0;
}
static void *dispatch(void *arg){
 (void)arg;
#ifdef UI_IPC_EVENTFD
 uint64_t value;if(read(dispatch_event,&value,sizeof value)!=sizeof value)return (void*)3;
 #ifdef UI_IPC_EVENTFD_MULTI
 if(value!=2)return (void*)2;
#else
 if(value!=1)return (void*)2;
#endif
#else
 pthread_mutex_lock(&mu);
 while(!phase)pthread_cond_wait(&cv,&mu);
 pthread_mutex_unlock(&mu);
#endif
 printf("UI_IPC_DISPATCH ms=%llu\n",(unsigned long long)time_ms());
 if(exact_write(ipc_fd,"P",1))return (void*)1;
 read_exact(ipc_fd,&digest,sizeof digest);
 printf("UI_IPC_REPLY ms=%llu hash=%llx\n",(unsigned long long)time_ms(),(unsigned long long)digest);
 pthread_mutex_lock(&mu);phase=2;pthread_cond_signal(&cv);pthread_mutex_unlock(&mu);
 return NULL;
}
static int worker(void){
 int sv[2];if(socketpair(AF_UNIX,SOCK_STREAM,0,sv))return 10;
 pid_t rp=fork();if(rp<0)return 11;
 if(!rp){close(sv[0]);_exit(renderer(sv[1]));}
 close(sv[1]);ipc_fd=sv[0];
 pid_t tp[3];for(unsigned j=0;j<3;j++){
  tp[j]=fork();if(tp[j]<0)return 12;
  if(!tp[j]){close(ipc_fd);_exit(traffic());}
 }
 struct client c=connect_client();
 bind_global(&c,6,22,"wl_seat");request(&c,22,1,(uint32_t[]){24},1,-1);roundtrip(&c);
 map_window(&c,"UI IPC response fixture",0xffff0000);
 pthread_t load[20],d;
 for(unsigned i=0;i<20;i++)if(pthread_create(&load[i],NULL,busy,(void*)(uintptr_t)i))return 13;
#ifdef UI_IPC_EVENTFD
 dispatch_event=eventfd(0,EFD_CLOEXEC
#ifdef UI_IPC_EVENTFD_SEMAPHORE
 |EFD_SEMAPHORE
#endif
 );
 if(dispatch_event<0)return 25;
#endif
 if(pthread_create(&d,NULL,dispatch,NULL))return 14;
 puts("UI_IPC_READY");
 for(;;){
  uint32_t h[2],v[256];read_exact(c.sock,h,8);
  unsigned z=h[1]>>16,op=h[1]&65535;
  if(z<8||z>sizeof v+8||z%4)return 15;
  if(z>8)read_exact(c.sock,v,z-8);
  if(h[0]==24&&op==3&&z==24&&v[2]==30&&v[3]==1)break;
 }
 printf("UI_IPC_KEY ms=%llu\n",(unsigned long long)time_ms());
#ifdef UI_IPC_EVENTFD
 uint64_t one=1;if(exact_write(dispatch_event,&one,sizeof one))return 26;
#ifdef UI_IPC_EVENTFD_MULTI
 if(exact_write(dispatch_event,&one,sizeof one))return 27;
#endif
 pthread_mutex_lock(&mu);
#else
 pthread_mutex_lock(&mu);phase=1;pthread_cond_signal(&cv);
#endif
 while(phase!=2)pthread_cond_wait(&cv,&mu);
 pthread_mutex_unlock(&mu);
 if(digest!=UINT64_C(0xbb784ce58c98a0f0))return 16;
 paint(&c,0xff00ff00);
 printf("UI_IPC_GREEN ms=%llu\n",(unsigned long long)time_ms());
 atomic_store(&stop,true);void *result;
 if(pthread_join(d,&result)||result)return 17;
 for(unsigned i=0;i<20;i++)if(pthread_join(load[i],NULL))return 18;
 int s;if(waitpid(rp,&s,0)!=rp||!WIFEXITED(s)||WEXITSTATUS(s))return 19;
 for(unsigned i=0;i<3;i++)if(waitpid(tp[i],&s,0)!=tp[i]||!WIFEXITED(s)||WEXITSTATUS(s))return 20;
 sleep(1);close_window(&c);close(ipc_fd);
#ifdef UI_IPC_EVENTFD
 close(dispatch_event);
#endif
 puts("UI_IPC_FIXTURE_OK");return 0;
}
int main(int argc,char **argv){
 setvbuf(stdout,NULL,_IONBF,0);
 if(argc>1)return !strcmp(argv[1],"traffic")?traffic():worker();
 pid_t p=fork();if(p<0)return 1;
 if(!p){execl("/apps/ui-ipc.elf","ui-ipc.elf","worker",NULL);_exit(127);}
 int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 2;
 return 0;
}
