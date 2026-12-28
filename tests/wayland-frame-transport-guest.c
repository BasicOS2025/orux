/* SPDX-License-Identifier: GPL-2.0-only */
/* Real two-process Wayland SHM frame transport; original synthetic colors,
 * no browser, media decoder, external network or audio. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <sys/wait.h>
#include <time.h>
enum { WIDTH=800,HEIGHT=450,VIDEO_W=800,VIDEO_H=450,OX=0,OY=0 };
static int fd=-1,mem=-1;static uint32_t *pixels;
static unsigned cb=30;

static void die(const char *s){perror(s);exit(1);}
static void request(unsigned obj,unsigned op,const uint32_t *words,unsigned n,int pass){
 uint32_t pkt[32]={obj,((n+2)*4)<<16|op};if(n>30)exit(2);
 if(n)memcpy(pkt+2,words,n*4);
 struct iovec iov={pkt,(n+2)*4};struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1};
 char ancillary[CMSG_SPACE(sizeof(int))]={0};
 if(pass>=0){msg.msg_control=ancillary;msg.msg_controllen=sizeof ancillary;struct cmsghdr*h=CMSG_FIRSTHDR(&msg);
 h->cmsg_level=SOL_SOCKET;h->cmsg_type=SCM_RIGHTS;h->cmsg_len=CMSG_LEN(sizeof(int));memcpy(CMSG_DATA(h),&pass,sizeof pass);}
 if(sendmsg(fd,&msg,0)!=(ssize_t)iov.iov_len)die("sendmsg");
}
static void read_exact(void *dst,size_t n){
 unsigned char *p=dst;
 while(n){ssize_t got=recv(fd,p,n,0);if(got<0&&(errno==EINTR||errno==EAGAIN)){usleep(1000);continue;}if(got<=0)die("recv");p+=got;n-=(size_t)got;}
}
static unsigned event(unsigned target,int *released){
 for(unsigned i=0;i<200;i++){
  uint32_t h[2],a[256];read_exact(h,8);unsigned bytes=h[1]>>16,op=h[1]&65535;
  if(bytes<8||bytes>sizeof a+8||bytes%4)exit(3);
  if(bytes>8)read_exact(a,bytes-8);
  if(h[0]==1&&op==0){fprintf(stderr,"Wayland error %u %u\n",a[0],a[1]);exit(4);}
  if(h[0]==6&&op==0&&bytes==12)request(6,3,a,1,-1);
  if(h[0]==13&&op==0&&bytes==8&&released)*released=1;
  if(h[0]==target&&op==0&&bytes>=12)return a[0];
  if(h[0]==10&&op==0&&bytes==12)request(10,4,a,1,-1);
 }
 exit(5);
}
static void roundtrip(int *released){uint32_t x=++cb;request(1,0,&x,1,-1);(void)event(x,released);}
static void bind_global(unsigned global,unsigned id,const char *name){
 uint32_t a[16]={global,(uint32_t)strlen(name)+1};unsigned n=(a[1]+3)/4;memcpy(a+2,name,a[1]);a[2+n]=1;a[3+n]=id;request(2,0,a,n+4,-1);
}
static void open_window(void){
 struct sockaddr_un a={.sun_family=AF_UNIX};strcpy(a.sun_path,"/tmp/orux-wayland-0");
 fd=socket(AF_UNIX,SOCK_STREAM,0);if(fd<0||connect(fd,(struct sockaddr*)&a,sizeof a))die("wayland");
 uint32_t reg=2;request(1,1,&reg,1,-1);roundtrip(NULL);
 bind_global(1,4,"wl_compositor");bind_global(2,5,"wl_shm");bind_global(3,6,"xdg_wm_base");roundtrip(NULL);
 uint32_t surf=9,role[]={10,9},top=11;request(4,0,&surf,1,-1);request(6,2,role,2,-1);request(10,1,&top,1,-1);
 const char title[]="BasicOS frame transport test";uint32_t t[16]={sizeof title};memcpy(t+1,title,sizeof title);
 request(11,2,t,1+(sizeof title+3)/4,-1);request(9,6,NULL,0,-1);
 uint32_t ack=event(10,NULL);request(10,4,&ack,1,-1);
 mem=memfd_create("vp9-shm",MFD_CLOEXEC);size_t size=(size_t)WIDTH*HEIGHT*4;
 if(mem<0||ftruncate(mem,size))die("memfd");
 pixels=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,mem,0);if(pixels==MAP_FAILED)die("mmap");
 memset(pixels,0,size);
 uint32_t pool[]={12,(uint32_t)size},buffer[]={13,0,WIDTH,HEIGHT,WIDTH*4,1};
 request(5,0,pool,2,mem);request(12,0,buffer,6,-1);roundtrip(NULL);
}

static uint64_t now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static int exact(int f,void *buf,size_t n,int wr){unsigned char *p=buf;while(n){ssize_t k=wr?write(f,p,n):read(f,p,n);if(k<0&&errno==EINTR)continue;if(k<=0)return -1;p+=k;n-=k;}return 0;}
static uint32_t color(unsigned i){return (i&1)?0x00dd2233u:0x0022bb66u;}
#ifdef FRAME_TRANSPORT_SCALAR
static void draw(unsigned frame){uint32_t c=color(frame),d=c^0x00ffffffu;for(unsigned y=0;y<HEIGHT;y++)for(unsigned x=0;x<WIDTH;x++)pixels[y*WIDTH+x]=(x>=frame*20&&x<frame*20+60&&y<90)?d:c;}
#else
static void fill32(uint32_t *p,size_t n,uint32_t c){__asm__ volatile("cld; rep stosl" : "+D"(p), "+c"(n) : "a"(c) : "memory","cc");}
static void draw(unsigned frame){uint32_t c=color(frame),d=c^0x00ffffffu;fill32(pixels,(size_t)WIDTH*HEIGHT,c);for(unsigned y=0;y<90;y++)fill32(pixels+y*WIDTH+frame*20,60,d);}
#endif
static int worker(void){
 setvbuf(stdout,NULL,_IONBF,0);open_window();int a[2],b[2];if(pipe(a)||pipe(b))return 20;pid_t child=fork();if(child<0)return 21;
 printf("FRAME_TRANSPORT_FORK pid=%d returned=%d fds=%d,%d,%d,%d wl=%d\n",getpid(),child,a[0],a[1],b[0],b[1],fd);if(!child){close(fd);close(a[1]);close(b[0]);for(unsigned i=1;i<=12;i++){unsigned f=0;if(exact(a[0],&f,sizeof f,0)||f!=i){printf("FRAME_TRANSPORT_CHILD_RX_FAIL frame=%u got=%u errno=%d\n",i,f,errno);_exit(22);}draw(i);if(exact(b[1],&i,sizeof i,1)){printf("FRAME_TRANSPORT_CHILD_TX_FAIL errno=%d\n",errno);_exit(23);}}close(a[0]);close(b[1]);_exit(0);}
 close(a[0]);close(b[1]);uint64_t all=now();for(unsigned i=1;i<=12;i++){
 uint64_t start=now();unsigned f=i,ack=0;int wr=exact(a[1],&f,sizeof f,1),we=errno,rd=wr?-2:exact(b[0],&ack,sizeof ack,0),re=errno;if(wr||rd||ack!=i){printf("FRAME_TRANSPORT_PARENT_FAIL wr=%d we=%d rd=%d re=%d ack=%u\n",wr,we,rd,re,ack);return 24;}uint64_t ready=now();
 if(pixels[(HEIGHT/2)*WIDTH+WIDTH/2]!=color(i)||pixels[30*WIDTH+i*20+10]!=(color(i)^0x00ffffffu))return 25;
 uint32_t attach[]={13,0,0},damage[]={0,0,WIDTH,HEIGHT},frame=++cb;request(9,1,attach,3,-1);request(9,2,damage,4,-1);request(9,3,&frame,1,-1);request(9,6,NULL,0,-1);int released=0;(void)event(frame,&released);roundtrip(&released);if(!released)return 26;
 printf("FRAME_TRANSPORT_READY %u producer_ms=%llu present_ms=%llu color=%06x\n",i,(unsigned long long)(ready-start),(unsigned long long)(now()-ready),color(i));if(i==1||i==12)sleep(4);
 }
 close(a[1]);close(b[0]);int st;if(waitpid(child,&st,0)!=child||!WIFEXITED(st)||WEXITSTATUS(st))return 27;
 printf("FRAME_TRANSPORT_12_OK elapsed_ms=%llu\n",(unsigned long long)(now()-all));munmap(pixels,(size_t)WIDTH*HEIGHT*4);close(mem);close(fd);return 0;
}

int main(int argc,char **argv){setvbuf(stdout,NULL,_IONBF,0);if(argc==2&&!strcmp(argv[1],"worker"))return worker();pid_t p=fork();if(p<0)return 28;if(!p){execl("/apps/frame-transport.elf","frame-transport.elf","worker",NULL);_exit(127);}int st;if(waitpid(p,&st,0)!=p||!WIFEXITED(st)||WEXITSTATUS(st))return 29;puts("FRAME_TRANSPORT_FIXTURE_OK");return 0;}
