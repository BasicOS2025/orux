/* SPDX-License-Identifier: GPL-2.0-only */
/* Real Debian libwayland-cursor, native Wayland server + Adwaita theme. */
#include <stdio.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <string.h>
#include <wayland-client.h>
#include <wayland-cursor.h>
static struct wl_shm *shm;
static void global(void *ctx,struct wl_registry *r,uint32_t name,const char *interface,uint32_t version){
    (void)ctx;(void)version;
    if(!strcmp(interface,"wl_shm"))shm=wl_registry_bind(r,name,&wl_shm_interface,1);
}
static void removed(void *ctx,struct wl_registry *r,uint32_t name){(void)ctx;(void)r;(void)name;}
static const struct wl_registry_listener listener={global,removed};
int main(void){
    struct wl_display *d=wl_display_connect(NULL);
    if(!d)return 1;
    struct wl_registry *r=wl_display_get_registry(d);
    if(!r||wl_registry_add_listener(r,&listener,NULL)||wl_display_roundtrip(d)<0||!shm)return 2;
    DIR *dir=opendir("/usr/share/icons/Adwaita/cursors");
    unsigned count=0,found=0;
    if(dir){struct dirent *e;while((e=readdir(dir))){count++;if(!strcmp(e->d_name,"left_ptr")){found++;printf("CURSOR_ENTRY type=%u\n",e->d_type);}}closedir(dir);}
    int fd=open("/usr/share/icons/Adwaita/cursors/left_ptr",O_RDONLY);
    struct stat st={0};char sig[5]={0};int statret=fd<0?-1:fstat(fd,&st);
    ssize_t readret=fd<0?-1:read(fd,sig,4);if(fd>=0)close(fd);
    printf("CURSOR_DIR entries=%u left=%u fd=%d stat=%d size=%lld read=%zd magic=%s\n",count,found,fd,statret,(long long)st.st_size,readret,sig);
    struct wl_cursor_theme *theme=wl_cursor_theme_load("Adwaita",24,shm);
    if(!theme){printf("CURSOR_THEME_NULL errno=%d\n",errno);return 3;}
    struct wl_cursor *p=wl_cursor_theme_get_cursor(theme,"left_ptr");
    if(!p||!p->image_count||!p->images[0]||!p->images[0]->width||!p->images[0]->height){printf("CURSOR_MISSING ptr=%p errno=%d default=%p\n",(void*)p,errno,(void*)wl_cursor_theme_get_cursor(theme,"default"));return 4;}
    if(!wl_cursor_image_get_buffer(p->images[0])||wl_display_roundtrip(d)<0)return 5;
    printf("WAYLAND_CURSOR_BUFFER_OK %ux%u images=%u\n",p->images[0]->width,p->images[0]->height,p->image_count);
    if(p->images[0]->width==24&&p->images[0]->height==24)puts("ADWAITA_24PX_DIMENSIONS_OK");
    else puts("CURSOR_FALLBACK_DIMENSIONS");
    wl_cursor_theme_destroy(theme);wl_shm_destroy(shm);wl_registry_destroy(r);wl_display_disconnect(d);
    return 0;
}
