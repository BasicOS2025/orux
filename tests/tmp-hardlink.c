/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static const char a[]="/tmp/basicos-link-a",b[]="/tmp/basicos-link-b",c[]="/tmp/basicos-link-c",d[]="/tmp/basicos-link-d";
int main(void){
    unlink(a);unlink(b);unlink(c);unlink(d);
    int fd=open(a,O_CREAT|O_EXCL|O_RDWR,0600);
    struct stat x,y;struct statx sx;
    if(fd<0||write(fd,"abc",3)!=3||fstat(fd,&x)||x.st_nlink!=1)return 1;
    if(link(a,b)||stat(a,&x)||stat(b,&y)||x.st_ino!=y.st_ino||x.st_nlink!=2||y.st_nlink!=2)return 2;
    int alias=open(b,O_RDWR);char data[4]={0};
    if(alias<0||pread(alias,data,3,0)!=3||memcmp(data,"abc",3)||pwrite(alias,"Z",1,1)!=1||pread(fd,data,3,0)!=3||memcmp(data,"aZc",3))return 3;
    if(statx(AT_FDCWD,b,0,STATX_BASIC_STATS,&sx)||sx.stx_nlink!=2||sx.stx_ino!=x.st_ino)return 4;
    errno=0;if(link(a,b)==0||errno!=EEXIST)return 5;
    int dir=open("/tmp",O_DIRECTORY|O_RDONLY);
    if(dir<0||linkat(dir,"basicos-link-b",dir,"basicos-link-c",0)||stat(c,&y)||y.st_nlink!=3||y.st_ino!=x.st_ino)return 6;
    DIR *list=opendir("/tmp");unsigned seen=0;struct dirent *ent;
    if(!list)return 7;
    while((ent=readdir(list))){
        if(!strcmp(ent->d_name,"basicos-link-a")||!strcmp(ent->d_name,"basicos-link-b")||!strcmp(ent->d_name,"basicos-link-c")){
            if(ent->d_ino!=x.st_ino)return 8;
            seen++;
        }
    }
    closedir(list);if(seen!=3)return 9;
    if(renameat(dir,"basicos-link-b",dir,"basicos-link-d")||stat(d,&y)||y.st_nlink!=3||y.st_ino!=x.st_ino)return 10;
    if(unlink(a)||stat(c,&y)||y.st_nlink!=2||fstat(fd,&x)||x.st_nlink!=2)return 11;
    if(rename(c,d)||stat(c,&y)||stat(d,&y)||y.st_nlink!=2)return 12;
    if(unlink(c)||stat(d,&y)||y.st_nlink!=1||fstat(alias,&x)||x.st_nlink!=1)return 13;
    if(unlink(d)||fstat(fd,&x)||x.st_nlink!=0||fstat(alias,&y)||y.st_nlink!=0||pread(fd,data,3,0)!=3||memcmp(data,"aZc",3))return 14;
    if(statx(fd,"",AT_EMPTY_PATH,STATX_BASIC_STATS,&sx)||sx.stx_nlink!=0)return 15;
    close(alias);close(fd);close(dir);
    puts("NATIVE_TMP_HARDLINK_INODE_NLINK_OK");return 0;
}
