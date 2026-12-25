/* SPDX-License-Identifier: GPL-2.0-only */
/* Real guest regression, build with gcc -O2 -static -no-pie.
 * Pre-create /tmp/orux-runtime/dbus-1/services and /tmp/unrelated
 * on the test exFAT disk. Run with "secure" for an empty services
 * directory or "stale" for a nonempty directory which must not be adopted.
 * Repeat after reopening an ELF process and after reboot. */
#include <fcntl.h>
#include <linux/stat.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
int main(int argc,char **argv){
    if(argc!=2||(strcmp(argv[1],"secure")&&strcmp(argv[1],"stale")))return 2;
    int stale=!strcmp(argv[1],"stale");
    const char *paths[]={"/tmp/orux-runtime","/tmp/orux-runtime/dbus-1",
                         "/tmp/orux-runtime/dbus-1/services","/tmp/unrelated"};
    for(unsigned i=0;i<sizeof(paths)/sizeof(paths[0]);i++){
        struct stat st={0},fs={0};struct statx sx={0};
        int fd=open(paths[i],O_RDONLY|O_DIRECTORY);
        if(fd<0||stat(paths[i],&st)||fstat(fd,&fs)||
           syscall(SYS_statx,AT_FDCWD,paths[i],0,STATX_BASIC_STATS,&sx)){
            perror(paths[i]);return 1;
        }
        close(fd);
        unsigned owned=i==0||(!stale&&i<3);
        unsigned uid=owned?1000:0,mode=owned?0700:0755;
        if(st.st_uid!=uid||fs.st_uid!=uid||sx.stx_uid!=uid||
           (st.st_mode&0777)!=mode||(fs.st_mode&0777)!=mode||(sx.stx_mode&0777)!=mode){
            fprintf(stderr,"Unexpected runtime ownership on %s\n",paths[i]);return 3;
        }
        printf("BASICOS_RUNTIME_STAT_OK %u uid=%u mode=%o\n",i,uid,mode);
    }
    puts(stale?"BASICOS_DBUS_STALE_REFUSED_OK":"BASICOS_DBUS_RUNTIME_OWNER_OK");
    return 0;
}
