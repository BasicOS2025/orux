/* SPDX-License-Identifier: GPL-2.0-only */
/* Uses the actual installed Debian GTK3/GDK runtime, no fake seat. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc,char **argv){
    if(setenv("GDK_BACKEND","wayland",1)||setenv("WAYLAND_DISPLAY","/tmp/orux-wayland-0",1)||
       setenv("XDG_RUNTIME_DIR","/tmp/orux-runtime",1)||setenv("XCURSOR_PATH","/usr/share/icons",1)||
       setenv("LANG","C.UTF-8",1))return 1;
    void *lib=dlopen("libgdk-3.so.0",RTLD_NOW|RTLD_LOCAL);
    if(!lib){fprintf(stderr,"GDK load: %s\n",dlerror());return 2;}
    int (*init)(int*,char***)=dlsym(lib,"gdk_init_check");
    void *(*display)(void)=dlsym(lib,"gdk_display_get_default");
    void *(*seat)(void*)=dlsym(lib,"gdk_display_get_default_seat");
    void *(*keyboard)(void*)=dlsym(lib,"gdk_seat_get_keyboard");
    void *(*pointer)(void*)=dlsym(lib,"gdk_seat_get_pointer");
    if(!init||!display||!seat||!keyboard||!pointer||!init(&argc,&argv))return 3;
    void *d=display(),*s=d?seat(d):NULL;
    if(!s){puts("GDK_SEAT_MISSING");return 4;}
    if(!keyboard(s)||!pointer(s))return 5;
    puts("NATIVE_GDK_WAYLAND_SEAT_KEYBOARD_POINTER_OK");return 0;
}
