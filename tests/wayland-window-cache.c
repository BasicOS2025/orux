/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual native Wayland wire clients, not a mocked compositor. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
struct client {int sock,mem;uint32_t *pixels;unsigned cb;bool activated,maximized;};
#ifndef REQUIRE_ACTIVATION
#define REQUIRE_ACTIVATION 0
#endif
#ifndef REQUIRE_ACTIONS
#define REQUIRE_ACTIONS 0
#endif
static void check_activation(bool actual,bool expected,const char *stage){
    if(REQUIRE_ACTIVATION&&actual!=expected){fprintf(stderr,"Wrong xdg activation at %s: %d expected %d\n",stage,actual,expected);exit(6);}
}
static void fail(const char *stage){perror(stage);exit(1);}
static void request(struct client *c,uint32_t obj,uint32_t op,const uint32_t *words,unsigned count,int fd){
    uint32_t packet[32]={obj,((count+2)*4)<<16|op};
    if(count>30)exit(2);
    if(count)memcpy(packet+2,words,count*4);
    struct iovec iov={packet,(count+2)*4};
    struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1};
    char ancillary[CMSG_SPACE(sizeof(int))]={0};
    if(fd>=0){
        msg.msg_control=ancillary;msg.msg_controllen=sizeof ancillary;
        struct cmsghdr *h=CMSG_FIRSTHDR(&msg);
        h->cmsg_level=SOL_SOCKET;h->cmsg_type=SCM_RIGHTS;h->cmsg_len=CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(h),&fd,sizeof fd);
    }
    if(sendmsg(c->sock,&msg,0)!=(ssize_t)iov.iov_len)fail("sendmsg");
}
static void read_exact(int fd,void *bytes,size_t n){
    unsigned char *p=bytes;
    while(n){
        ssize_t got=recv(fd,p,n,0);
        if(got<0&&(errno==EINTR||errno==EAGAIN)){usleep(1000);continue;}
        if(got<=0)fail("recv");
        p+=got;n-=(size_t)got;
    }
}
static uint32_t serial(struct client *c,uint32_t target){
    for(unsigned i=0;i<100;i++){
        uint32_t h[2],data[256];read_exact(c->sock,h,8);
        unsigned bytes=h[1]>>16,op=h[1]&65535;
        if(bytes<8||bytes>sizeof(data)+8||bytes%4)exit(3);
        if(bytes>8)read_exact(c->sock,data,bytes-8);
        if(h[0]==1&&op==0){fprintf(stderr,"Wayland protocol error object=%u code=%u\n",data[0],data[1]);exit(4);}
        if(h[0]==11&&op==0&&bytes>=20){
            unsigned count=data[2];
            if(count>bytes-20||count%4)exit(7);
            c->activated=c->maximized=false;
            for(unsigned k=0;k<count/4;k++){if(data[3+k]==4)c->activated=true;if(data[3+k]==1)c->maximized=true;}
        }
        if(h[0]==target&&op==0&&bytes==12)return data[0];
        if(h[0]==10&&op==0&&bytes==12)request(c,10,4,data,1,-1);
    }
    exit(5);
}
static void roundtrip(struct client *c){
    uint32_t cb=++c->cb;request(c,1,0,&cb,1,-1);(void)serial(c,cb);
}
static void bind_global(struct client *c,unsigned global,unsigned id,const char *name){
    uint32_t words[16]={global,(uint32_t)strlen(name)+1};
    unsigned n=(words[1]+3)/4;
    memcpy(words+2,name,words[1]);words[2+n]=1;words[3+n]=id;
    request(c,2,0,words,n+4,-1);
}
static struct client connect_client(void){
    struct client c={.sock=socket(AF_UNIX,SOCK_STREAM,0),.mem=-1,.cb=30};
    struct sockaddr_un addr={.sun_family=AF_UNIX};strcpy(addr.sun_path,"/tmp/orux-wayland-0");
    if(c.sock<0||connect(c.sock,(struct sockaddr*)&addr,sizeof addr))fail("connect");
    uint32_t reg=2;request(&c,1,1,&reg,1,-1);roundtrip(&c);
    bind_global(&c,1,4,"wl_compositor");bind_global(&c,2,5,"wl_shm");bind_global(&c,3,6,"xdg_wm_base");
    roundtrip(&c);return c;
}
static void paint(struct client *c,uint32_t color){
    for(unsigned i=0;i<16;i++)c->pixels[i]=color;
    uint32_t a[]={13,0,0};request(c,9,1,a,3,-1);request(c,9,6,NULL,0,-1);roundtrip(c);
}
static void map_window(struct client *c,const char *title,uint32_t color){
    uint32_t surf=9,xdg[]={10,9},top=11;
    request(c,4,0,&surf,1,-1);request(c,6,2,xdg,2,-1);request(c,10,1,&top,1,-1);
    uint32_t t[16]={0};t[0]=(uint32_t)strlen(title)+1;memcpy(t+1,title,t[0]);
    request(c,11,2,t,1+(t[0]+3)/4,-1);
    request(c,9,6,NULL,0,-1);uint32_t ack=serial(c,10);request(c,10,4,&ack,1,-1);
    c->mem=memfd_create("window",MFD_CLOEXEC);
    if(c->mem<0||ftruncate(c->mem,64))fail("memfd");
    c->pixels=mmap(NULL,64,PROT_READ|PROT_WRITE,MAP_SHARED,c->mem,0);
    if(c->pixels==MAP_FAILED)fail("mmap");
    uint32_t pool[]={12,64};request(c,5,0,pool,2,c->mem);
    uint32_t buffer[]={13,0,4,4,16,1};request(c,12,0,buffer,6,-1);
    paint(c,color);
}
static void close_window(struct client *c){
    request(c,11,0,NULL,0,-1);request(c,10,0,NULL,0,-1);request(c,9,0,NULL,0,-1);
    request(c,13,0,NULL,0,-1);request(c,12,1,NULL,0,-1);roundtrip(c);
    munmap(c->pixels,64);close(c->mem);close(c->sock);
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    struct client a=connect_client(),b=connect_client();
    map_window(&a,"WINDOW A",0xffff0000);
    check_activation(a.activated,true,"first map");
    map_window(&b,"WINDOW B",0xff0000ff);roundtrip(&a);
    check_activation(a.activated,false,"background A");
    check_activation(b.activated,true,"foreground B");
    puts("NATIVE_WINDOW_B_FRONT");sleep(6);
    paint(&a,0xff00ff00);
    check_activation(a.activated,false,"background repaint");
    puts("NATIVE_WINDOW_A_REPAINT");sleep(6);
#if REQUIRE_ACTIONS
    request(&b,11,9,NULL,0,-1);roundtrip(&b);
    if(!b.maximized)exit(10);
    puts("NATIVE_WINDOW_B_MAXIMIZED");sleep(6);
    request(&b,11,10,NULL,0,-1);roundtrip(&b);
    if(b.maximized)exit(11);
    puts("NATIVE_WINDOW_B_NORMAL");sleep(6);
    request(&b,11,13,NULL,0,-1);roundtrip(&b);roundtrip(&a);
    check_activation(a.activated,true,"minimized B restore A");
    check_activation(b.activated,false,"minimized B");
    puts("NATIVE_WINDOW_B_MINIMIZED");sleep(8);
    /* Host test sends the actual compositor Alt+Tab shortcut. */
    roundtrip(&a);roundtrip(&b);
    check_activation(b.activated,true,"Alt+Tab restored B");
    check_activation(a.activated,false,"Alt+Tab background A");
    puts("NATIVE_XDG_ACTIONS_OK");
    puts("NATIVE_WINDOW_B_RESTORED");sleep(6);
#endif
    close_window(&b);roundtrip(&a);
    check_activation(a.activated,true,"restore A");
    if(REQUIRE_ACTIVATION)puts("NATIVE_XDG_ACTIVATION_STATE_OK");
    puts("NATIVE_WINDOW_B_CLOSED");sleep(6);
    close_window(&a);puts("NATIVE_WINDOW_CACHE_PROBE_DONE");return 0;
}
