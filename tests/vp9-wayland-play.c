/* SPDX-License-Identifier: GPL-2.0-only */
/* Render the first 12 decoded frames of the repository's original silent
 * VP9 fixture to a real native Wayland SHM toplevel. No browser or audio.
 * Build with libvpx 1.15 headers/library; see tests/vp9-decode.c for IVF. */
#define _GNU_SOURCE
#include <vpx/vpx_decoder.h>
#include <vpx/vp8dx.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
enum { WIDTH=800,HEIGHT=600,VIDEO_W=320,VIDEO_H=180,OX=240,OY=210 };
static int fd=-1,mem=-1;static uint32_t *pixels;
static unsigned cb=30,frames;
static uint32_t hash=2166136261u;
static int reference_only;
static void die(const char *s){perror(s);exit(1);}
static uint32_t le32(const unsigned char*p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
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
 const char title[]="BasicOS native VP9 test";uint32_t t[16]={sizeof title};memcpy(t+1,title,sizeof title);
 request(11,2,t,1+(sizeof title+3)/4,-1);request(9,6,NULL,0,-1);
 uint32_t ack=event(10,NULL);request(10,4,&ack,1,-1);
 mem=memfd_create("vp9-shm",MFD_CLOEXEC);size_t size=(size_t)WIDTH*HEIGHT*4;
 if(mem<0||ftruncate(mem,size))die("memfd");
 pixels=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,mem,0);if(pixels==MAP_FAILED)die("mmap");
 memset(pixels,0,size);
 uint32_t pool[]={12,(uint32_t)size},buffer[]={13,0,WIDTH,HEIGHT,WIDTH*4,1};
 request(5,0,pool,2,mem);request(12,0,buffer,6,-1);roundtrip(NULL);
}
static unsigned clip(int x){return x<0?0:x>255?255:(unsigned)x;}
static uint32_t rgb(const vpx_image_t *img,unsigned x,unsigned y){
 int a=(int)img->planes[0][y*img->stride[0]+x]-16;
 int u=(int)img->planes[1][(y/2)*img->stride[1]+x/2]-128;
 int v=(int)img->planes[2][(y/2)*img->stride[2]+x/2]-128;
 return (clip((298*a+409*v+128)>>8)<<16)|(clip((298*a-100*u-208*v+128)>>8)<<8)|clip((298*a+516*u+128)>>8);
}
static int present(vpx_image_t *img){
 if(img->fmt!=VPX_IMG_FMT_I420||img->d_w!=VIDEO_W||img->d_h!=VIDEO_H)return 1;
 ++frames;
 for(unsigned y=0;y<VIDEO_H;y++)for(unsigned x=0;x<VIDEO_W;x++){
  uint32_t c=rgb(img,x,y);
  if(!reference_only)pixels[(OY+y)*WIDTH+OX+x]=c;
  if(x%7==0)hash=(hash^c)*16777619u;
 }
 if(!reference_only){
  uint32_t attach[]={13,0,0},damage[]={OX,OY,VIDEO_W,VIDEO_H},frame=++cb;
  request(9,1,attach,3,-1);request(9,2,damage,4,-1);request(9,3,&frame,1,-1);request(9,6,NULL,0,-1);
  int released=0;(void)event(frame,&released);roundtrip(&released);if(!released)return 2;
 }
 if(frames==1||frames==12){
  printf("NATIVE_VP9_FRAME_READY %u CENTER %06x HASH %08x\n",frames,rgb(img,VIDEO_W/2,VIDEO_H/2),hash);
  if(!reference_only)sleep(frames==1?2:5);
 }
 return 0;
}
int main(int argc,char **argv){
 setvbuf(stdout,NULL,_IONBF,0);
 reference_only=argc>2&&!strcmp(argv[2],"reference");
 const char *path=argc>1?argv[1]:"/usr/share/basicos-probe.ivf";
 FILE *f=fopen(path,"rb");if(!f)die("ivf");
 unsigned char hdr[32],fh[12];if(fread(hdr,1,32,f)!=32||memcmp(hdr,"DKIF",4)||memcmp(hdr+8,"VP90",4))return 6;
 if(!reference_only)open_window();
 vpx_codec_ctx_t ctx;vpx_codec_dec_cfg_t cfg={.threads=1,.w=VIDEO_W,.h=VIDEO_H};memset(&ctx,0,sizeof ctx);
 if(vpx_codec_dec_init(&ctx,vpx_codec_vp9_dx(),&cfg,0)!=VPX_CODEC_OK)return 7;
 unsigned char *packet=malloc(1024*1024);if(!packet)return 8;
 while(frames<12&&fread(fh,1,12,f)==12){
  uint32_t n=le32(fh);if(!n||n>1024*1024||fread(packet,1,n,f)!=n)return 9;
  if(vpx_codec_decode(&ctx,packet,n,NULL,0)!=VPX_CODEC_OK)return 10;
  vpx_codec_iter_t iter=NULL;vpx_image_t *img;
  while(frames<12&&(img=vpx_codec_get_frame(&ctx,&iter))){if(present(img))return 11;}
 }
 vpx_codec_destroy(&ctx);free(packet);fclose(f);
 if(frames!=12||hash!=0x783b53a7u)return 12;
 printf("NATIVE_VP9_WAYLAND_12_FRAMES_OK HASH %08x\n",hash);
 if(!reference_only){munmap(pixels,(size_t)WIDTH*HEIGHT*4);close(mem);close(fd);}
 return 0;
}
