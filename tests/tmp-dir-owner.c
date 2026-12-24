/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int main(int argc,char **argv){
 const char path[]="/tmp/basicos-dir-owner-probe";struct stat st;struct statx sx;
 if(argc!=2)return 1;
 if(!strcmp(argv[1],"create")){if(mkdir(path,0700))return 2;}
 else if(strcmp(argv[1],"check"))return 3;
 uid_t uid=getuid();if(!uid||stat(path,&st)||st.st_uid!=uid||(st.st_mode&0777)!=0700)return 4;
 int fd=open(path,O_RDONLY|O_DIRECTORY);if(fd<0||fstat(fd,&st)||st.st_uid!=uid||(st.st_mode&0777)!=0700)return 5;
 close(fd);if(statx(AT_FDCWD,path,0,STATX_UID|STATX_MODE,&sx)||sx.stx_uid!=uid||(sx.stx_mode&0777)!=0700)return 6;
 if(stat("/tmp",&st)||st.st_uid!=0)return 7;
 puts("TMP_DIRECTORY_OWNER_OK");return 0;
}
