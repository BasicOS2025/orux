/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void){
 const char *d="/tmp/rmdir-probe",*f="/tmp/rmdir-probe/file",*a="/tmp/rmdir-probe/alias";
 if(mkdir(d,0700))return 1;
 int fd=open(f,O_CREAT|O_RDWR,0600);if(fd<0||write(fd,"a",1)!=1)return 2;
 errno=0;if(rmdir(d)!=-1||errno!=ENOTEMPTY)return 3;
 errno=0;if(unlink(d)!=-1||errno!=EISDIR)return 4;
 if(link(f,a)||unlink(f))return 5;
 errno=0;if(rmdir(d)!=-1||errno!=ENOTEMPTY)return 6;
 if(unlink(a)||close(fd))return 7;
 fd=open(d,O_RDONLY|O_DIRECTORY);if(fd<0)return 8;
 errno=0;if(rmdir(d)!=-1||errno!=EBUSY)return 9;
 if(close(fd))return 10;
 int parent=open("/tmp",O_RDONLY|O_DIRECTORY);
 if(parent<0||unlinkat(parent,"rmdir-probe",AT_REMOVEDIR)||close(parent))return 11;
 struct stat st;errno=0;if(stat(d,&st)!=-1||errno!=ENOENT)return 12;
 if(mkdir(d,0700)||rmdir(d))return 13;
 errno=0;if(rmdir("/tmp/orux-runtime")!=-1||errno!=EACCES)return 14;
 puts("NATIVE_TMP_RMDIR_EMPTY_REFS_PROTECTED_OK");return 0;
}
