/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void){
    int f=memfd_create("resize",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    int alias=dup(f);struct stat st;
    if(f<0||alias<0||fcntl(alias,F_ADD_SEALS,F_SEAL_SHRINK)<0)return 1;
    if(posix_fallocate(f,0,2304)||fstat(alias,&st)||st.st_size!=2304)return 2;
    unsigned char *p=mmap(NULL,2304,PROT_READ|PROT_WRITE,MAP_SHARED,alias,0);
    if(p==MAP_FAILED)return 3;
    p[2303]=0x78;
    if(posix_fallocate(f,2304,3264)||fstat(alias,&st)||st.st_size!=5568)return 4;
    unsigned char *q=mremap(p,2304,5568,MREMAP_MAYMOVE);
    if(q==MAP_FAILED||q[2303]!=0x78||q[2304]||q[5567])return 5;
    q[5567]=0x73;
    unsigned char *r=mmap(NULL,5568,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(r==MAP_FAILED||r[2303]!=0x78||r[5567]!=0x73)return 6;
    if(fcntl(alias,F_ADD_SEALS,F_SEAL_GROW)<0||!(fcntl(f,F_GET_SEALS)&F_SEAL_GROW))return 7;
    errno=0;if(fallocate(f,0,0,8192)==0||errno!=EPERM)return 8;
    if(munmap(q,5568)||munmap(r,5568)||close(alias)||close(f))return 9;
    puts("MEMFD_SHARED_POOL_GROW_OK");return 0;
}
