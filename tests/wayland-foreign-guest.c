/* SPDX-License-Identifier: GPL-2.0-only */
/* Isolated trusted-panel fixture; never replaces real LXQt in production. */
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
struct foreign {uint32_t id;char title[96],app_id[96];unsigned state;bool closed;};
struct client {int sock,mem;uint32_t *pixels;unsigned cb;bool activated,maximized,foreign_seen,close_request;
    struct foreign handles[8];unsigned handle_count;};
#ifndef CHECK_UNTRUSTED
#define CHECK_UNTRUSTED 0
#endif
static struct foreign *find_handle(struct client *c,uint32_t id){
    for(unsigned i=0;i<c->handle_count;i++)if(c->handles[i].id==id)return &c->handles[i];
    return NULL;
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
        if(h[0]==2&&op==0&&bytes>=20&&data[0]==10)c->foreign_seen=true;
        if(h[0]==20&&op==0&&bytes==12){
            if(c->handle_count==8||data[0]<0xff000000u)exit(30);
            c->handles[c->handle_count++]=(struct foreign){.id=data[0]};
        }
        struct foreign *handle=find_handle(c,h[0]);
        if(handle){
            if((op==0||op==1)&&bytes>=12&&data[0]&&data[0]<=96){
                char *dst=op==0?handle->title:handle->app_id;memcpy(dst,data+1,data[0]);dst[95]=0;
            }
            if(op==4&&bytes>=12&&data[0]<=bytes-12){
                handle->state=0;
                for(unsigned i=0;i<data[0]/4;i++)if(data[1+i]<3)handle->state|=1u<<data[1+i];
            }
            if(op==6)handle->closed=true;
        }
        if(h[0]==11&&op==1&&bytes==8)c->close_request=true;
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
    request(c,11,2,t,1+(t[0]+3)/4,-1);request(c,11,3,t,1+(t[0]+3)/4,-1);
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
    struct client a=connect_client();
    if(CHECK_UNTRUSTED){
        if(a.foreign_seen)return 40;
        close(a.sock);puts("FOREIGN_MANAGER_HIDDEN_FROM_ORDINARY_CLIENT_OK");return 0;
    }
    if(!a.foreign_seen)return 41;
    struct client b=connect_client(),panel=connect_client();
    bind_global(&panel,10,20,"zwlr_foreign_toplevel_manager_v1");
    bind_global(&panel,4,21,"wl_output");bind_global(&panel,6,22,"wl_seat");roundtrip(&panel);
    map_window(&a,"A",0xffff0000);map_window(&b,"B",0xff0000ff);roundtrip(&a);roundtrip(&panel);
    if(panel.handle_count!=2)return 42;
    struct foreign *ha=NULL,*hb=NULL;
    for(unsigned i=0;i<2;i++){
        if(!strcmp(panel.handles[i].title,"A"))ha=&panel.handles[i];
        if(!strcmp(panel.handles[i].title,"B"))hb=&panel.handles[i];
    }
    if(!ha||!hb||strcmp(ha->app_id,"A")||strcmp(hb->app_id,"B")||ha->state!=0||hb->state!=4)return 43;
    uint32_t seat=22;request(&panel,ha->id,4,&seat,1,-1);
    roundtrip(&a);roundtrip(&b);roundtrip(&panel);
    if(!a.activated||b.activated||ha->state!=4||hb->state!=0)return 44;
    request(&panel,ha->id,2,NULL,0,-1);roundtrip(&a);roundtrip(&b);roundtrip(&panel);
    if(a.activated||!b.activated||ha->state!=2||hb->state!=4)return 45;
    request(&panel,ha->id,3,NULL,0,-1);roundtrip(&a);roundtrip(&b);roundtrip(&panel);
    if(!a.activated||ha->state!=4)return 46;
    request(&panel,ha->id,0,NULL,0,-1);roundtrip(&a);roundtrip(&panel);
    if(!a.maximized||ha->state!=5)return 47;
    request(&panel,ha->id,1,NULL,0,-1);roundtrip(&a);roundtrip(&panel);
    if(a.maximized||ha->state!=4)return 48;
    request(&panel,ha->id,5,NULL,0,-1);roundtrip(&a);
    if(!a.close_request)return 49;
    close_window(&a);roundtrip(&b);roundtrip(&panel);
    if(!ha->closed||!b.activated||hb->state!=4)return 50;
    request(&panel,ha->id,5,NULL,0,-1);roundtrip(&b);roundtrip(&panel);
    if(b.close_request)return 51;
    request(&panel,ha->id,7,NULL,0,-1);roundtrip(&panel);
    close_window(&b);roundtrip(&panel);
    if(!hb->closed)return 52;
    request(&panel,hb->id,7,NULL,0,-1);request(&panel,20,0,NULL,0,-1);
    close(panel.sock);
    puts("NATIVE_FOREIGN_TASKBAR_ACTIONS_OK");return 0;
}
