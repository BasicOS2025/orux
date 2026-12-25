/* SPDX-License-Identifier: GPL-2.0-only */
/* A deliberate ninth-window failure on the real bounded compositor.
   Reuse the test-only wire client, not a production application. */
#define main viewport_positive_main
#include "wayland-viewport-guest.c"
#undef main
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);struct client c={.sock=socket(AF_UNIX,SOCK_STREAM,0),.cb=100};
    struct sockaddr_un addr={.sun_family=AF_UNIX};strcpy(addr.sun_path,"/tmp/orux-wayland-0");
    if(c.sock<0||connect(c.sock,(struct sockaddr*)&addr,sizeof addr))fail("connect");
    request(&c,1,1,(uint32_t[]){2},1,-1);roundtrip(&c);
    bind_global(&c,1,4,"wl_compositor");bind_global(&c,2,5,"wl_shm");bind_global(&c,3,6,"xdg_wm_base");roundtrip(&c);
    int fd;uint32_t *pixels=buffer_file(&c,12,13,&fd);for(unsigned i=0;i<16;i++)pixels[i]=0xffff00ffu;
    for(unsigned i=0;i<9;i++){
        unsigned surface=50+i*3,xdg=surface+1,top=surface+2;
        request(&c,4,0,(uint32_t[]){surface},1,-1);request(&c,6,2,(uint32_t[]){xdg,surface},2,-1);
        request(&c,xdg,1,(uint32_t[]){top},1,-1);commit(&c,surface);
        uint32_t ack=serial(&c,xdg);request(&c,xdg,4,&ack,1,-1);attach(&c,surface,13);
        if(i<8){commit(&c,surface);roundtrip(&c);continue;}
        puts("BASICOS_BACKING_EIGHT_READY");sleep(8);
        uint32_t packet[]={surface,(8u<<16)|6};errno=0;
        ssize_t sent=send(c.sock,packet,sizeof packet,MSG_NOSIGNAL);
        if(sent!=-1||errno!=EPROTO){fprintf(stderr,"unexpected ninth frame result %ld errno %d\n",(long)sent,errno);return 82;}
        puts("BASICOS_BACKING_NINTH_REJECTED");
    }
    munmap(pixels,64);close(fd);close(c.sock);puts("BASICOS_BACKING_GUEST_OK");return 0;
}
