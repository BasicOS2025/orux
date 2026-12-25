/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only trusted launcher fixture. The production runtime uses actual LXQt. */
#define main foreign_fixture_main
#include "wayland-foreign-guest.c"
#undef main
#include <sys/wait.h>
static int panel(void){
 struct client c=connect_client();puts("BASICOS_UI_FIXTURE_CONNECTED");
 bind_global(&c,4,21,"wl_output");bind_global(&c,5,22,"zwlr_layer_shell_v1");
 bind_global(&c,6,23,"wl_seat");request(&c,23,0,(uint32_t[]){24},1,-1);roundtrip(&c);puts("BASICOS_UI_FIXTURE_SEAT");
 request(&c,4,0,(uint32_t[]){9},1,-1);
 uint32_t role[]={10,9,21,2,6,0,0};memcpy(role+5,"panel",6);
 request(&c,22,0,role,7,-1);
 request(&c,10,0,(uint32_t[]){1024,40},2,-1);
 request(&c,10,1,(uint32_t[]){13},1,-1);
 request(&c,9,6,NULL,0,-1);puts("BASICOS_UI_FIXTURE_CONFIGURE_WAIT");uint32_t ack=0;while(!ack){uint32_t h[2],a[256];read_exact(c.sock,h,8);unsigned n=h[1]>>16;if(n<8||n>sizeof a+8||n%4)return 5;if(n>8)read_exact(c.sock,a,n-8);if(h[0]==10&&(h[1]&65535)==0&&n==20)ack=a[0];}puts("BASICOS_UI_FIXTURE_CONFIGURED");
 request(&c,10,6,&ack,1,-1);
 c.mem=memfd_create("launch-panel",MFD_CLOEXEC);if(c.mem<0||ftruncate(c.mem,64))fail("memfd");
 c.pixels=mmap(NULL,64,PROT_READ|PROT_WRITE,MAP_SHARED,c.mem,0);if(c.pixels==MAP_FAILED)fail("mmap");
 for(unsigned i=0;i<16;i++)c.pixels[i]=0xff4169a0;
 request(&c,5,0,(uint32_t[]){12,64},2,c.mem);
 request(&c,12,0,(uint32_t[]){13,0,4,4,16,1},6,-1);
 request(&c,9,1,(uint32_t[]){13,0,0},3,-1);request(&c,9,6,NULL,0,-1);roundtrip(&c);
 puts("BASICOS_UI_FIXTURE_PANEL_READY");
 for(;;){
  uint32_t h[2],a[256];read_exact(c.sock,h,8);unsigned bytes=h[1]>>16,op=h[1]&65535;
  if(bytes<8||bytes>sizeof a+8||bytes%4)return 2;
  if(bytes>8)read_exact(c.sock,a,bytes-8);
  if(h[0]==24&&op==3&&bytes==24&&a[2]==0x110&&a[3]==1)break;
 }
 puts("BASICOS_UI_FIXTURE_BUTTON_RECEIVED");
 pid_t pid=fork();if(pid<0)fail("fork");
 if(!pid){execl("/usr/bin/ui-launch-window","ui-launch-window",NULL);_exit(127);}
 int st;if(waitpid(pid,&st,0)!=pid||!WIFEXITED(st)||WEXITSTATUS(st))return 3;
 return 0;
}
int main(int argc,char **argv){
 (void)argc;setvbuf(stdout,NULL,_IONBF,0);
 if(strstr(argv[0],"lxqt-panel"))return panel();
 if(strstr(argv[0],"ui-launch-window")){
  struct client c=connect_client();map_window(&c,"Launch fixture",0xff20c070);
  puts("BASICOS_UI_FIXTURE_WINDOW_READY");sleep(5);close_window(&c);return 0;
 }
 pid_t pid=fork();if(pid<0)fail("fork");
 if(!pid){execl("/usr/bin/lxqt-panel","lxqt-panel",NULL);_exit(127);}
 int st;if(waitpid(pid,&st,0)!=pid||!WIFEXITED(st)||WEXITSTATUS(st))return 4;
 puts("BASICOS_UI_FIXTURE_OK");return 0;
}
