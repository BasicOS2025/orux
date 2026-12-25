/* SPDX-License-Identifier: GPL-2.0-only */
/* A real client checks the received compositor keymap fd with actual xkbcommon. */
#define _GNU_SOURCE
#define main viewport_main
#include "wayland-viewport-guest.c"
#undef main
#include <dlfcn.h>
#include <time.h>

static uint64_t milliseconds(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))fail("clock");
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    struct client c={.sock=socket(AF_UNIX,SOCK_STREAM,0),.cb=40};
    struct sockaddr_un addr={.sun_family=AF_UNIX};
    strcpy(addr.sun_path,"/tmp/orux-wayland-0");
    if(c.sock<0||connect(c.sock,(struct sockaddr*)&addr,sizeof addr))fail("connect");
    request(&c,1,1,(uint32_t[]){2},1,-1);roundtrip(&c);
    bind_global(&c,6,4,"wl_seat");
    request(&c,4,1,(uint32_t[]){5},1,-1);
    unsigned char pending[4096];size_t used=0;int fd=-1;unsigned size=0;
    while(!size){
        struct iovec iov={pending+used,sizeof pending-used};
        char ancillary[CMSG_SPACE(sizeof(int))]={0};
        struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1,.msg_control=ancillary,.msg_controllen=sizeof ancillary};
        ssize_t n=recvmsg(c.sock,&msg,0);
        if(n<0&&(errno==EINTR||errno==EAGAIN)){usleep(1000);continue;}
        if(n<=0||msg.msg_flags&MSG_CTRUNC)fail("recv keymap");
        used+=(size_t)n;
        for(struct cmsghdr *h=CMSG_FIRSTHDR(&msg);h;h=CMSG_NXTHDR(&msg,h)){
            if(h->cmsg_level==SOL_SOCKET&&h->cmsg_type==SCM_RIGHTS&&h->cmsg_len==CMSG_LEN(sizeof(int))){
                if(fd>=0)return 2;
                memcpy(&fd,CMSG_DATA(h),sizeof fd);
            }
        }
        size_t off=0;
        while(used-off>=8){
            uint32_t head[2];memcpy(head,pending+off,8);
            unsigned bytes=head[1]>>16,op=head[1]&65535;
            if(bytes<8||bytes>sizeof pending||bytes%4)return 3;
            if(bytes>used-off)break;
            if(head[0]==5&&op==0&&bytes==16){
                uint32_t event[2];memcpy(event,pending+off+8,8);
                if(event[0]!=1||fd<0||!event[1]||event[1]>131072)return 4;
                size=event[1];break;
            }
            off+=bytes;
        }
        memmove(pending,pending+off,used-off);used-=off;
    }
    const char *map=mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0);
    if(map==MAP_FAILED)fail("keymap mmap");
    if(map[size-1]||strncmp(map,"xkb_keymap",10))return 5;
    uint64_t hash=UINT64_C(14695981039346656037);
    for(unsigned i=0;i<size;++i)hash=(hash^(unsigned char)map[i])*UINT64_C(1099511628211);
    void *lib=dlopen("libxkbcommon.so.0",RTLD_NOW|RTLD_LOCAL);
    if(!lib){fprintf(stderr,"xkb load %s\n",dlerror());return 6;}
    void *(*context)(int)=dlsym(lib,"xkb_context_new");
    void *(*parse)(void*,const char*,int,int)=dlsym(lib,"xkb_keymap_new_from_string");
    int (*symbols)(void*,unsigned,unsigned,unsigned,const unsigned **)=dlsym(lib,"xkb_keymap_key_get_syms_by_level");
    void (*drop_map)(void*)=dlsym(lib,"xkb_keymap_unref");
    void (*drop_context)(void*)=dlsym(lib,"xkb_context_unref");
    if(!context||!parse||!symbols||!drop_map||!drop_context)return 7;
    uint64_t start=milliseconds();
    void *ctx=context(size>4096?1:0),*key=ctx?parse(ctx,map,1,0):NULL;
    uint64_t elapsed=milliseconds()-start;
    const unsigned *sym=NULL;
    if(!key||symbols(key,38,0,0,&sym)!=1||!sym||*sym!='a')return 8;
    printf("BASICOS_XKB_KEYMAP_OK bytes=%u hash=%016llx parse_ms=%llu include_free=%u\n",size,(unsigned long long)hash,(unsigned long long)elapsed,size>4096);
    drop_map(key);drop_context(ctx);munmap((void*)map,size);close(fd);close(c.sock);
    return 0;
}
