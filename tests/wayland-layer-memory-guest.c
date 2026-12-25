/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual wire client. A full-size layer and panel expand/shrink, then
   disconnect while both buffers remain mapped; verify backing reclamation. */
#define main original_boot_layer_main
#include "lxqt-boot-layer-guest.c"
#undef main
static void resize_panel(unsigned h,unsigned buf){
    uint32_t sz[]={800,h};request(14,0,sz,2,-1);request(13,6,NULL,0,-1);
    uint32_t ack=event(14);request(14,6,&ack,1,-1);
    uint32_t attach[]={buf,0,0};request(13,1,attach,3,-1);request(13,6,NULL,0,-1);roundtrip();
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    struct sockaddr_un addr={.sun_family=AF_UNIX};strcpy(addr.sun_path,"/tmp/orux-wayland-0");
    fd=socket(AF_UNIX,SOCK_STREAM,0);if(fd<0||connect(fd,(struct sockaddr*)&addr,sizeof addr))die("connect");
    uint32_t registry=2;request(1,1,&registry,1,-1);roundtrip();
    bind_global(1,4,"wl_compositor");bind_global(2,5,"wl_shm");
    bind_global(4,6,"wl_output");bind_global(5,7,"zwlr_layer_shell_v1");roundtrip();
    mem=memfd_create("layer-memory",MFD_CLOEXEC);if(mem<0||ftruncate(mem,128))die("memfd");
    uint32_t *pixels=mmap(NULL,128,PROT_READ|PROT_WRITE,MAP_SHARED,mem,0);if(pixels==MAP_FAILED)die("mmap");
    for(unsigned i=0;i<16;i++){pixels[i]=0xff295b83;pixels[16+i]=0xffb0a070;}
    uint32_t pool[]={8,128},background[]={9,0,4,4,16,1},panel[]={10,64,4,4,16,1};
    request(5,0,pool,2,mem);request(8,0,background,6,-1);request(8,0,panel,6,-1);
    layer(11,12,0,800,600,15,9,"desktop");
    layer(13,14,2,800,28,13,10,"panel");puts("BASICOS_LAYER_SMALL_READY");sleep(3);
    resize_panel(104,10);puts("BASICOS_LAYER_LARGE_READY");sleep(3);
    resize_panel(28,10);puts("BASICOS_LAYER_SHRUNK_READY");sleep(3);
    munmap(pixels,128);close(mem);close(fd);
    puts("BASICOS_LAYER_MEMORY_GUEST_OK");return 0;
}
