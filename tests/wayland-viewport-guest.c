/* SPDX-License-Identifier: GPL-2.0-only */
/* Disposable VM client for real retained SHM viewport and sub-surface frames. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
struct client {int sock;unsigned cb;bool viewport_seen;};
static void fail(const char *stage){perror(stage);exit(1);}
static void request(struct client *c,uint32_t obj,uint32_t op,const uint32_t *words,unsigned count,int fd){
    uint32_t packet[32]={obj,((count+2)*4)<<16|op};
    if(count>30)exit(2);
    if(count)memcpy(packet+2,words,count*4);
    struct iovec iov={packet,(count+2)*4};struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1};
    char ancillary[CMSG_SPACE(sizeof(int))]={0};
    if(fd>=0){msg.msg_control=ancillary;msg.msg_controllen=sizeof ancillary;
        struct cmsghdr *h=CMSG_FIRSTHDR(&msg);h->cmsg_level=SOL_SOCKET;h->cmsg_type=SCM_RIGHTS;h->cmsg_len=CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(h),&fd,sizeof fd);}
    if(sendmsg(c->sock,&msg,0)!=(ssize_t)iov.iov_len)fail("sendmsg");
}
static void read_exact(int fd,void *bytes,size_t n){
    unsigned char *p=bytes;
    while(n){ssize_t got=recv(fd,p,n,0);
        if(got<0&&(errno==EINTR||errno==EAGAIN)){usleep(1000);continue;}
        if(got<=0)fail("recv");
        p+=got;n-=(size_t)got;}
}
static uint32_t serial(struct client *c,uint32_t target){
    for(unsigned i=0;i<100;i++){
        uint32_t h[2],data[256];read_exact(c->sock,h,8);unsigned bytes=h[1]>>16,op=h[1]&65535;
        if(bytes<8||bytes>sizeof(data)+8||bytes%4)exit(3);
        if(bytes>8)read_exact(c->sock,data,bytes-8);
        if(h[0]==1&&op==0){fprintf(stderr,"Wayland protocol error object=%u code=%u\n",data[0],data[1]);exit(4);}
        if(h[0]==2&&op==0&&bytes>=20&&data[0]==11)c->viewport_seen=true;
        if(h[0]==target&&op==0&&bytes==12)return data[0];
        if(h[0]==10&&op==0&&bytes==12)request(c,10,4,data,1,-1);
    }
    exit(5);
}
static void roundtrip(struct client *c){uint32_t cb=++c->cb;request(c,1,0,&cb,1,-1);(void)serial(c,cb);}
static void bind_global(struct client *c,unsigned global,unsigned id,const char *name){
    uint32_t words[16]={global,(uint32_t)strlen(name)+1};unsigned n=(words[1]+3)/4;
    memcpy(words+2,name,words[1]);words[2+n]=1;words[3+n]=id;request(c,2,0,words,n+4,-1);
}
static void *buffer_file(struct client *c,unsigned pool,unsigned buffer,int *fd){
    *fd=memfd_create("viewport",MFD_CLOEXEC);if(*fd<0||ftruncate(*fd,64))fail("memfd");
    void *p=mmap(NULL,64,PROT_READ|PROT_WRITE,MAP_SHARED,*fd,0);if(p==MAP_FAILED)fail("mmap");
    request(c,5,0,(uint32_t[]){pool,64},2,*fd);
    request(c,pool,0,(uint32_t[]){buffer,0,4,4,16,1},6,-1);return p;
}
static void attach(struct client *c,unsigned surface,unsigned buffer){request(c,surface,1,(uint32_t[]){buffer,0,0},3,-1);}
static void commit(struct client *c,unsigned surface){request(c,surface,6,NULL,0,-1);}
static void marker(struct client *c,const char *text){roundtrip(c);puts(text);sleep(12);}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);struct client c={.sock=socket(AF_UNIX,SOCK_STREAM,0),.cb=40};
    struct sockaddr_un addr={.sun_family=AF_UNIX};strcpy(addr.sun_path,"/tmp/orux-wayland-0");
    if(c.sock<0||connect(c.sock,(struct sockaddr*)&addr,sizeof addr))fail("connect");
    request(&c,1,1,(uint32_t[]){2},1,-1);roundtrip(&c);if(!c.viewport_seen)return 70;
    bind_global(&c,1,4,"wl_compositor");bind_global(&c,2,5,"wl_shm");bind_global(&c,3,6,"xdg_wm_base");
    bind_global(&c,7,7,"wl_subcompositor");bind_global(&c,11,14,"wp_viewporter");roundtrip(&c);
    request(&c,4,0,(uint32_t[]){9},1,-1);request(&c,6,2,(uint32_t[]){10,9},2,-1);request(&c,10,1,(uint32_t[]){11},1,-1);
    uint32_t title[16]={0};title[0]=20;memcpy(title+1,"Viewport actual SHM",20);request(&c,11,2,title,1+(title[0]+3)/4,-1);
    commit(&c,9);uint32_t ack=serial(&c,10);request(&c,10,4,&ack,1,-1);
    int fd;uint32_t *pixels=buffer_file(&c,12,13,&fd);for(unsigned i=0;i<16;i++)pixels[i]=(i%4)<2?0xffff0000u:0xff00ff00u;
    attach(&c,9,13);commit(&c,9);roundtrip(&c);
    /* Reuse the released client buffer; viewport-only commits must sample
       the compositor-owned original, not these blue replacement bytes. */
    for(unsigned i=0;i<16;i++)pixels[i]=0xff0000ffu;
    request(&c,14,1,(uint32_t[]){15,9},2,-1);
    request(&c,15,1,(uint32_t[]){0,0,512,1024},4,-1);request(&c,15,2,(uint32_t[]){800,600},2,-1);commit(&c,9);
    marker(&c,"BASICOS_VIEWPORT_RED_READY");
    request(&c,15,1,(uint32_t[]){512,0,512,1024},4,-1);commit(&c,9);marker(&c,"BASICOS_VIEWPORT_GREEN_READY");
    request(&c,15,0,NULL,0,-1);commit(&c,9);marker(&c,"BASICOS_VIEWPORT_RESET_READY");
    /* Synchronized child: a destroyed committed proxy and a newer pending
       attach must not change the blue content until the next child commit. */
    request(&c,4,0,(uint32_t[]){20},1,-1);request(&c,7,1,(uint32_t[]){21,20,9},3,-1);
    request(&c,21,1,(uint32_t[]){100,100},2,-1);request(&c,14,1,(uint32_t[]){22,20},2,-1);
    request(&c,22,2,(uint32_t[]){200,150},2,-1);
    int subfd;uint32_t *sub=buffer_file(&c,23,24,&subfd);for(unsigned i=0;i<16;i++)sub[i]=0xff0000ffu;
    attach(&c,20,24);commit(&c,20);roundtrip(&c);request(&c,24,0,NULL,0,-1);
    for(unsigned i=0;i<16;i++)sub[i]=0xffffff00u;
    request(&c,23,0,(uint32_t[]){25,0,4,4,16,1},6,-1);attach(&c,20,25);commit(&c,9);
    marker(&c,"BASICOS_VIEWPORT_BLUE_READY");
    commit(&c,20);roundtrip(&c);request(&c,25,0,NULL,0,-1);commit(&c,9);
    marker(&c,"BASICOS_VIEWPORT_YELLOW_READY");
    request(&c,22,0,NULL,0,-1);request(&c,21,0,NULL,0,-1);request(&c,20,0,NULL,0,-1);request(&c,23,1,NULL,0,-1);
    request(&c,11,0,NULL,0,-1);request(&c,10,0,NULL,0,-1);request(&c,9,0,NULL,0,-1);request(&c,13,0,NULL,0,-1);request(&c,12,1,NULL,0,-1);roundtrip(&c);
    munmap(sub,64);close(subfd);munmap(pixels,64);close(fd);close(c.sock);puts("BASICOS_VIEWPORT_GUEST_OK");return 0;
}
