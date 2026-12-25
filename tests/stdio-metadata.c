/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <stdio.h>
static int check(int fd){
    struct stat a,b;struct statx x={0};
    if(fstat(fd,&a)||fstatat(fd,"",&b,AT_EMPTY_PATH)||
       statx(fd,"",AT_EMPTY_PATH,STATX_BASIC_STATS,&x))return 1;
    if(!S_ISCHR(a.st_mode)||!S_ISCHR(b.st_mode)||!S_ISCHR(x.stx_mode))return 2;
    if(a.st_ino!=b.st_ino||a.st_ino!=x.stx_ino||a.st_dev!=b.st_dev||
       a.st_dev!=makedev(x.stx_dev_major,x.stx_dev_minor)||
       a.st_rdev!=b.st_rdev||a.st_rdev!=makedev(x.stx_rdev_major,x.stx_rdev_minor))return 3;
    return 0;
}
int main(void){
    int r=check(1);if(r){fprintf(stderr,"STDOUT stat=%d errno=%d\n",r,errno);return 10+r;}
    int dupfd=dup(1);if(dupfd<3||check(dupfd))return 20;
    if(close(dupfd)||check(1))return 21;
    struct stat st;struct statx x={0};
    errno=0;if(fstat(dupfd,&st)!=-1||errno!=EBADF)return 22;
    errno=0;if(fstatat(dupfd,"",&st,AT_EMPTY_PATH)!=-1||errno!=EBADF)return 23;
    errno=0;if(statx(dupfd,"",AT_EMPTY_PATH,STATX_BASIC_STATS,&x)!=-1||errno!=EBADF)return 24;
    int n=open("/dev/null",O_RDWR);if(n<0||check(n))return 25;
    if(fstat(n,&st)||st.st_rdev!=makedev(1,3)||close(n))return 26;
    if(write(1,"STDIO_METADATA_OK\n",18)!=18)return 27;
    return 0;
}
