/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
static int run(void){
 const char *path="/etc/ssl/basicos-fixture-ca.pem";
 int fd=open(path,O_RDONLY);if(fd<0)return 2;
 unsigned char expected[4096];ssize_t n=read(fd,expected,sizeof expected);if(n<1024||n>4096)return 3;
 if(lseek(fd,0,SEEK_SET)!=0)return 4;
 unsigned char *a=mmap(NULL,64u<<20,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 if(a==MAP_FAILED||(uintptr_t)a<UINT64_C(0x100000000))return 5;
 if(mprotect(a,4096,PROT_READ|PROT_WRITE)||mprotect(a+4096,4096,PROT_READ|PROT_WRITE))return 6;
 memset(a,0xa5,4096);memset(a+4096,0x5a,4096);
 unsigned char *dst=a+4096-848;
 ssize_t got=read(fd,dst,n);printf("FILE_SPAN_READ got=%zd expected=%zd errno=%d\n",got,n,errno);
 if(got!=n||memcmp(dst,expected,n)||lseek(fd,0,SEEK_CUR)!=n)return 7;
 if(lseek(fd,0,SEEK_SET)!=0)return 8;
 memset(dst,0xa5,848);if(mprotect(a+4096,4096,PROT_READ))return 9;
 errno=0;got=read(fd,dst,n);if(got!=-1||errno!=EFAULT||lseek(fd,0,SEEK_CUR)!=0)return 10;
 for(unsigned i=0;i<848;i++)if(dst[i]!=0xa5)return 11;
 if(mprotect(a+4096,4096,PROT_READ|PROT_WRITE))return 12;
 got=pread(fd,dst,n-7,7);if(got!=n-7||memcmp(dst,expected+7,n-7)||lseek(fd,0,SEEK_CUR)!=0)return 13;
 if(munmap(a,64u<<20))return 14;
 close(fd);puts("FILE_SPAN_READ_PREAD_PROTECTION_OK");return 0;
}
int main(int argc,char **argv){(void)argv;setvbuf(stdout,NULL,_IONBF,0);if(argc>1)return run();pid_t p=fork();if(p<0)return 15;if(!p){execl("/apps/file-span.elf","file-span.elf","worker",NULL);_exit(127);}int s;if(waitpid(p,&s,0)!=p||!WIFEXITED(s)||WEXITSTATUS(s))return 16;return 0;}
