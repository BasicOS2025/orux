/* SPDX-License-Identifier: GPL-2.0-only */
/* Real Wayland wire fixture: a desktop arrives before the top panel.
 * Test-only, never install as a production LXQt session. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
static int fd,mem;static unsigned callback=30;
static void die(const char *s){perror(s);exit(1);}
static void request(unsigned obj,unsigned op,const uint32_t *words,unsigned count,int sendfd){
 uint32_t packet[32]={obj,((count+2)*4)<<16|op};
 if(count>30)exit(2);
 if(count)memcpy(packet+2,words,count*4);
 struct iovec iov={packet,(count+2)*4};struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1};
 char ancillary[CMSG_SPACE(sizeof(int))]={0};
 if(sendfd>=0){msg.msg_control=ancillary;msg.msg_controllen=sizeof ancillary;struct cmsghdr*h=CMSG_FIRSTHDR(&msg);
 h->cmsg_level=SOL_SOCKET;h->cmsg_type=SCM_RIGHTS;h->cmsg_len=CMSG_LEN(sizeof(int));memcpy(CMSG_DATA(h),&sendfd,sizeof sendfd);}
 if(sendmsg(fd,&msg,0)!=(ssize_t)iov.iov_len)die("sendmsg");
}
static void read_exact(void *dst,size_t n){
 unsigned char *p=dst;
 while(n){ssize_t got=recv(fd,p,n,0);if(got<0&&(errno==EINTR||errno==EAGAIN)){usleep(1000);continue;}if(got<=0)die("recv");p+=got;n-=(size_t)got;}
}
static unsigned event(unsigned target){
 for(unsigned i=0;i<100;i++){uint32_t h[2],a[256];read_exact(h,8);unsigned bytes=h[1]>>16,op=h[1]&65535;
  if(bytes<8||bytes>sizeof a+8||bytes%4)exit(3);
  if(bytes>8)read_exact(a,bytes-8);
  if(h[0]==1&&op==0){fprintf(stderr,"Wayland error %u %u\n",a[0],a[1]);exit(4);}
  if(h[0]==target&&op==0&&bytes>=12)return a[0];}
 exit(5);
}
static void roundtrip(void){uint32_t x=++callback;request(1,0,&x,1,-1);(void)event(x);}
static void bind_global(unsigned global,unsigned id,const char *name){
 uint32_t a[16]={global,(uint32_t)strlen(name)+1};unsigned n=(a[1]+3)/4;memcpy(a+2,name,a[1]);a[2+n]=1;a[3+n]=id;request(2,0,a,n+4,-1);
}
static void layer(unsigned surf,unsigned role,unsigned order,unsigned width,unsigned height,unsigned anchor,unsigned buf,const char*name){
 request(4,0,&surf,1,-1);
 uint32_t a[16]={role,surf,6,order,(uint32_t)strlen(name)+1};memcpy(a+5,name,a[4]);request(7,0,a,5+(a[4]+3)/4,-1);
 uint32_t sz[]={width,height};request(role,0,sz,2,-1);request(role,1,&anchor,1,-1);
 request(surf,6,NULL,0,-1);uint32_t ack=event(role);request(role,6,&ack,1,-1);
 uint32_t attach[]={buf,0,0};request(surf,1,attach,3,-1);request(surf,6,NULL,0,-1);roundtrip();
}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);
#ifdef TEST_BOOT_AUX
 /* Emulate a critical startup that exceeds the old watchdog before the
    optional process even exists. Both are real guest processes. */
 sleep(47);
 pid_t worker=fork();if(worker<0)die("fork");
 if(!worker){execl("/usr/bin/lxqt-notificationd","lxqt-notificationd",NULL);_exit(127);}
 puts("NATIVE_BOOT_AUX_SPAWNED");usleep(700000);
#endif
 struct sockaddr_un addr={.sun_family=AF_UNIX};strcpy(addr.sun_path,"/tmp/orux-wayland-0");
 fd=socket(AF_UNIX,SOCK_STREAM,0);if(fd<0||connect(fd,(struct sockaddr*)&addr,sizeof addr))die("connect");
 uint32_t registry=2;request(1,1,&registry,1,-1);roundtrip();
 bind_global(1,4,"wl_compositor");bind_global(2,5,"wl_shm");bind_global(4,6,"wl_output");bind_global(5,7,"zwlr_layer_shell_v1");roundtrip();
 mem=memfd_create("boot-layer",MFD_CLOEXEC);if(mem<0||ftruncate(mem,128))die("memfd");
 uint32_t *pixels=mmap(NULL,128,PROT_READ|PROT_WRITE,MAP_SHARED,mem,0);if(pixels==MAP_FAILED)die("mmap");
 for(unsigned i=0;i<16;i++){pixels[i]=0xff295b83;pixels[16+i]=0xffb0a070;}
 uint32_t pool[]={8,128},background[]={9,0,4,4,16,1},panel[]={10,64,4,4,16,1};
 request(5,0,pool,2,mem);request(8,0,background,6,-1);request(8,0,panel,6,-1);
 layer(11,12,0,800,600,15,9,"desktop");
 puts("NATIVE_BOOT_BACKGROUND_COMMITTED");usleep(300000);
 layer(13,14,2,800,28,13,10,"panel");
 puts("NATIVE_BOOT_PANEL_COMMITTED");usleep(300000);
#ifdef TEST_BOOT_AUX
 int status;if(waitpid(worker,&status,0)!=worker||!WIFEXITED(status)||WEXITSTATUS(status))return 6;
#endif
 puts("NATIVE_BOOT_LAYER_SEQUENCE_OK");return 0;
}
