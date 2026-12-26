/* SPDX-License-Identifier: GPL-2.0-only */
#define main unused_foreign_main
#include "wayland-foreign-guest.c"
#include <arpa/inet.h>
#undef main
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <sys/wait.h>
static atomic_bool stop;
static void *busy(void *data){
 volatile uint64_t i=(uintptr_t)data+1;
 while(!atomic_load_explicit(&stop,memory_order_relaxed)){
  for(unsigned n=0;n<8192;n++)i=i*UINT64_C(6364136223846793005)+1;
 }
 return NULL;
}
static void *network_busy(void *unused){
 (void)unused;
 int fd=socket(AF_INET,SOCK_STREAM,0);
 struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(38185),.sin_addr.s_addr=htonl(0x0a000202)};
 if(fd<0||connect(fd,(struct sockaddr*)&addr,sizeof addr)||send(fd,"R",1,0)!=1)return (void*)1;
 unsigned char record[4096];read_exact(fd,record,sizeof record);
 for(unsigned i=0;i<sizeof record;i++)if(record[i]!=(unsigned char)(i*17+9))return (void*)2;
 puts("UI_NET_READER_ACTIVE");
 volatile uint64_t v=1;
 while(!atomic_load_explicit(&stop,memory_order_relaxed))
  for(unsigned n=0;n<8192;n++)v=v*UINT64_C(6364136223846793005)+1;
 if(send(fd,"D",1,0)!=1)return (void*)3;
 close(fd);return NULL;
}
static int worker(void){
 struct client c=connect_client();
 bind_global(&c,6,22,"wl_seat");request(&c,22,1,(uint32_t[]){24},1,-1);roundtrip(&c);
 map_window(&c,"UI response fixture",0xffff0000);
 pthread_t net,ids[20];
 for(unsigned i=0;i<20;i++)if(pthread_create(&ids[i],NULL,busy,(void*)(uintptr_t)i))return 2;
 puts("UI_RESPONSE_FIXTURE_READY");
 if(pthread_create(&net,NULL,network_busy,NULL))return 6;
 for(;;){
  uint32_t h[2],d[256];read_exact(c.sock,h,8);
  unsigned z=h[1]>>16,op=h[1]&65535;
  if(z<8||z>sizeof d+8||z%4)return 3;
  if(z>8)read_exact(c.sock,d,z-8);
  if(h[0]==24&&op==3&&z==24&&d[2]==30&&d[3]==1)break;
 }
 puts("UI_RESPONSE_KEY_RECEIVED");
 paint(&c,0xff00ff00);puts("UI_RESPONSE_GREEN_FRAME");
 atomic_store_explicit(&stop,true,memory_order_relaxed);
 for(unsigned i=0;i<20;i++)pthread_join(ids[i],NULL);
 void *net_status=NULL;if(pthread_join(net,&net_status)||net_status)return 7;
 sleep(1);close_window(&c);
 return 0;
}
int main(int argc,char**argv){(void)argv;
 setvbuf(stdout,NULL,_IONBF,0);
 if(argc>1)return worker();
 pid_t p=fork();if(p<0)return 1;
 if(!p){execl("/apps/ui-net-response.elf","ui-net-response.elf","worker",NULL);_exit(127);}
 int st;if(waitpid(p,&st,0)!=p||!WIFEXITED(st)||WEXITSTATUS(st))return 4;
 puts("UI_RESPONSE_FIXTURE_OK");return 0;
}
