/* SPDX-License-Identifier: GPL-2.0-only */
/* Guest regression: compile static and run with a mounted exFAT system disk.
 * Pass "absent" to verify no root mount is invented without a disk. */
#include <errno.h>
#include <fcntl.h>
#include <mntent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int main(int argc,char **argv){
    const char *paths[]={"/proc/mounts","/proc/self/mounts"};
    int absent=argc==2&&!strcmp(argv[1],"absent");
    for(unsigned i=0;i<2;i++){
        int fd=open(paths[i],O_RDONLY);
        if(absent){
            if(fd>=0||errno!=ENOENT)return 1;
            continue;
        }
        if(fd<0){perror(paths[i]);return 2;}
        struct stat a={0},b={0};
        if(stat(paths[i],&a)||fstat(fd,&b)||a.st_uid||b.st_uid||
           (a.st_mode&0777)!=0444||(b.st_mode&0777)!=0444)return 3;
        close(fd);
        FILE *f=setmntent(paths[i],"r");if(!f)return 4;
        struct mntent *e=getmntent(f);
        if(!e||strcmp(e->mnt_fsname,"basicos")||strcmp(e->mnt_dir,"/")||
           strcmp(e->mnt_type,"exfat")||strcmp(e->mnt_opts,"rw")||
           e->mnt_freq||e->mnt_passno||getmntent(f))return 5;
        endmntent(f);
        errno=0;fd=open(paths[i],O_WRONLY|O_TRUNC);
        if(fd>=0||errno!=EROFS)return 6;
    }
    puts(absent?"BASICOS_PROC_MOUNTS_ABSENT_OK":"BASICOS_PROC_MOUNTS_READONLY_OK");
    return 0;
}
