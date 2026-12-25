/* SPDX-License-Identifier: GPL-2.0-only */
/* Two native Wayland clients transfer real guest clipboard bytes over a pipe. */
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
static const char content[]="BasicOS native clipboard";
struct client {
    int sock,mem,pending[16];uint32_t *pixels;unsigned cb,fd_count;
    uint32_t input_serial,offer,selected;
    bool activated,maximized,text_offered,surface_alive;
    unsigned sent,cancelled,selection_events;
};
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
static int pop_fd(struct client *c){
    if(!c->fd_count){fprintf(stderr,"missing SCM_RIGHTS\n");exit(12);}
    int fd=c->pending[0];for(unsigned i=1;i<c->fd_count;i++)c->pending[i-1]=c->pending[i];
    c->fd_count--;return fd;
}
static void read_exact(struct client *c,void *bytes,size_t n){
    unsigned char *p=bytes;
    while(n){
        struct iovec iov={p,n};
        char ancillary[CMSG_SPACE(16*sizeof(int))]={0};
        struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1,.msg_control=ancillary,.msg_controllen=sizeof ancillary};
        ssize_t got=recvmsg(c->sock,&msg,0);
        if(got<0&&(errno==EINTR||errno==EAGAIN)){usleep(1000);continue;}
        if(got<=0)fail("recvmsg");
        for(struct cmsghdr *h=CMSG_FIRSTHDR(&msg);h;h=CMSG_NXTHDR(&msg,h)){
            if(h->cmsg_level!=SOL_SOCKET||h->cmsg_type!=SCM_RIGHTS||h->cmsg_len<CMSG_LEN(0))exit(13);
            unsigned count=(h->cmsg_len-CMSG_LEN(0))/sizeof(int);
            if(c->fd_count+count>16)exit(14);
            memcpy(c->pending+c->fd_count,CMSG_DATA(h),count*sizeof(int));c->fd_count+=count;
        }
        p+=got;n-=(size_t)got;
    }
}
static uint32_t serial(struct client *c,uint32_t target){
    for(unsigned i=0;i<100;i++){
        uint32_t h[2],data[256];read_exact(c,h,8);
        unsigned bytes=h[1]>>16,op=h[1]&65535;
        if(bytes<8||bytes>sizeof(data)+8||bytes%4)exit(3);
        if(bytes>8)read_exact(c,data,bytes-8);
        if(h[0]==1&&op==0){fprintf(stderr,"Wayland protocol error object=%u code=%u\n",data[0],data[1]);exit(4);}
        if(h[0]==11&&op==0&&bytes>=20){
            unsigned count=data[2];
            if(count>bytes-20||count%4)exit(7);
            c->activated=c->maximized=false;
            for(unsigned k=0;k<count/4;k++){if(data[3+k]==4)c->activated=true;if(data[3+k]==1)c->maximized=true;}
        }
        if(h[0]==8&&op==0){int keymap=pop_fd(c);close(keymap);}
        if(h[0]==8&&op==1){if(!c->selection_events)exit(26);c->input_serial=data[0];}
        if(h[0]==8&&op==2){if(c->selected)request(c,c->selected,2,NULL,0,-1);c->selected=0;}
        if(h[0]==22&&op==0){c->offer=data[0];c->text_offered=false;}
        if(h[0]==c->offer&&op==0&&bytes>=16){
            if(data[0]==11&&!memcmp(data+1,"text/plain",11))c->text_offered=true;
        }
        if(h[0]==22&&op==5){c->selected=data[0];c->selection_events++;}
        if(h[0]==21&&op==1){
            int fd=pop_fd(c);if(write(fd,content,sizeof(content)-1)!=(ssize_t)(sizeof(content)-1))fail("clipboard write");
            close(fd);c->sent++;
        }
        if(h[0]==21&&op==2)c->cancelled++;
        if(h[0]==target&&op==0&&bytes==12)return data[0];
        if(c->surface_alive&&h[0]==10&&op==0&&bytes==12)request(c,10,4,data,1,-1);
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
    bind_global(&c,6,7,"wl_seat");bind_global(&c,9,20,"wl_data_device_manager");
    uint32_t keyboard=8,device[]={22,7};
    request(&c,7,1,&keyboard,1,-1);request(&c,20,1,device,2,-1);
    roundtrip(&c);return c;
}
static void paint(struct client *c,uint32_t color){
    for(unsigned i=0;i<16;i++)c->pixels[i]=color;
    uint32_t a[]={13,0,0};request(c,9,1,a,3,-1);request(c,9,6,NULL,0,-1);roundtrip(c);
}
static void map_window(struct client *c,const char *title,uint32_t color){
    uint32_t surf=9,xdg[]={10,9},top=11;c->surface_alive=true;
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
    roundtrip(c);c->surface_alive=false;
    request(c,11,0,NULL,0,-1);request(c,10,0,NULL,0,-1);request(c,9,0,NULL,0,-1);
    request(c,13,0,NULL,0,-1);request(c,12,1,NULL,0,-1);roundtrip(c);
    munmap(c->pixels,64);close(c->mem);close(c->sock);
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    struct client a=connect_client(),b=connect_client();
    if(a.selection_events||b.selection_events)return 27;
    map_window(&a,"CLIPBOARD SOURCE",0xffff0000);
    if(!a.input_serial||!a.activated)return 20;
    uint32_t source=21,mime[4]={11,0,0,0};memcpy(mime+1,"text/plain",11);
    request(&a,20,0,&source,1,-1);request(&a,21,0,mime,4,-1);
    uint32_t selection[]={21,a.input_serial};request(&a,22,1,selection,2,-1);roundtrip(&a);
    if(!a.selected||!a.text_offered)return 21;
    uint32_t stale=a.input_serial;
    map_window(&b,"CLIPBOARD TARGET",0xff0000ff);roundtrip(&a);
    if(!b.activated||!b.selected||!b.text_offered||a.selected||a.activated)return 22;
    /* An unfocused source cannot clear the current selection using stale serials. */
    uint32_t denied[]={0,stale};request(&a,22,1,denied,2,-1);roundtrip(&a);roundtrip(&b);
    if(!b.selected||a.cancelled)return 23;
    int pipefd[2];if(pipe2(pipefd,O_CLOEXEC))fail("pipe2");
    request(&b,b.selected,1,mime,4,pipefd[1]);close(pipefd[1]);
    roundtrip(&b);roundtrip(&a);
    char received[64]={0};ssize_t n=read(pipefd[0],received,sizeof received);
    if(n!=(ssize_t)sizeof(content)-1||memcmp(received,content,n)||read(pipefd[0],received,sizeof received)!=0||a.sent!=1)return 24;
    close(pipefd[0]);puts("NATIVE_CLIPBOARD_REAL_BYTES_OK");
    uint32_t clear_selection[]={0,b.input_serial};request(&b,22,1,clear_selection,2,-1);roundtrip(&b);roundtrip(&a);
    if(b.selected||a.cancelled!=1)return 25;
    request(&a,21,1,NULL,0,-1);roundtrip(&a);
    close_window(&b);close_window(&a);
    puts("NATIVE_WAYLAND_CLIPBOARD_PIPE_OK");return 0;
}
