/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void){
    const char *path="/tmp/basicos-low-global";
    unlink(path);int f=open(path,O_RDWR|O_CREAT|O_EXCL,0600);
    struct stat st;
    if(f<0||ftruncate(f,64*1024)||fstat(f,&st)||st.st_size!=64*1024)return 1;
    unsigned char *p=mmap(NULL,64*1024,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(p==MAP_FAILED)return 2;
    p[0]=0x51;p[65535]=0x72;
    unsigned char *alias=mmap(NULL,64*1024,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(alias==MAP_FAILED||alias[65535]!=0x72)return 3;
    if(ftruncate(f,256*1024)||fstat(f,&st)||st.st_size!=256*1024)return 4;
    unsigned char *q=mremap(p,64*1024,256*1024,MREMAP_MAYMOVE);
    if(q==MAP_FAILED||q[0]!=0x51||q[65535]!=0x72||q[65536]||alias[0]!=0x51)return 5;
    q[65535]=0x33;q[256*1024-1]=0x66;
    unsigned char v=0;if(alias[65535]!=0x33||pread(f,&v,1,256*1024-1)!=1||v!=0x66)return 6;
    if(munmap(q,256*1024)||munmap(alias,64*1024)||close(f)||unlink(path))return 7;
    puts("NATIVE_TMP_GLOBAL_LOW_POOL_OK");return 0;
}
