/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void){
 const char *path="/tmp/basicos-mode-probe";
 int fd=open(path,O_CREAT|O_TRUNC|O_RDWR,0600);struct stat st;
 if(fd<0||fstat(fd,&st)||(st.st_mode&0777)!=0600)return 1;
 if(chmod(path,0400)||stat(path,&st)||(st.st_mode&0777)!=0400)return 2;
 errno=0;if(open(path,O_WRONLY)!=-1||errno!=EACCES)return 3;
 errno=0;if(access(path,W_OK)!=-1||errno!=EACCES)return 4;
 if(fchmod(fd,0640)||fstat(fd,&st)||(st.st_mode&0777)!=0640)return 5;
 if(fchmodat(AT_FDCWD,path,0600,0)||stat(path,&st)||(st.st_mode&0777)!=0600)return 6;
 errno=0;if(chmod("/etc/hosts",0777)!=-1||errno!=EROFS)return 7;
 errno=0;if(chmod(path,04755)!=-1||errno!=EOPNOTSUPP)return 8;
 close(fd);unlink(path);errno=0;if(chmod(path,0600)!=-1||errno!=ENOENT)return 9;
 puts("TMP_MODE_CHMOD_FCHMOD_ACCESS_OK");return 0;
}
