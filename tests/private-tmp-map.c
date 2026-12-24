/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
int main(void){
 const char *path="/tmp/basicos-private-map-test";
 int fd=open(path,O_CREAT|O_TRUNC|O_RDWR,0600);if(fd<0)return 1;
 if(write(fd,"first",5)!=5||lseek(fd,4096,SEEK_SET)!=4096||write(fd,"second",6)!=6)return 2;
 char *p=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,4096);
 if(p==MAP_FAILED){perror("private mmap");return 3;}
 if(memcmp(p,"second",6)||p[6]!=0||p[4095]!=0)return 4;
 p[0]='S';char b[6];if(pread(fd,b,6,4096)!=6||memcmp(b,"second",6))return 5;
 close(fd);unlink(path);if(p[0]!='S'||p[5]!='d')return 6;
 if(munmap(p,4096))return 7;
 fd=open(path,O_CREAT|O_TRUNC|O_WRONLY,0600);if(fd<0||write(fd,"x",1)!=1)return 8;
 errno=0;if(mmap(0,4096,PROT_READ,MAP_PRIVATE,fd,0)!=MAP_FAILED||errno!=EACCES)return 9;
 close(fd);unlink(path);puts("PRIVATE_TMP_MAP_SNAPSHOT_OK");return 0;
}
