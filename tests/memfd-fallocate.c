/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void){
    int f=memfd_create("cursor",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    struct stat st;
    if(f<0||fstat(f,&st)||st.st_size)return 1;
    if(posix_fallocate(f,0,2304)||fstat(f,&st)||st.st_size!=2304)return 2;
    unsigned char *p=mmap(NULL,2304,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    unsigned char *q=mmap(NULL,2304,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(p==MAP_FAILED||q==MAP_FAILED)return 3;
    for(unsigned i=0;i<2304;i++)if(p[i]||q[i])return 4;
    p[2303]=0x72;if(q[2303]!=0x72)return 5;
    if(posix_fallocate(f,0,2304)||q[2303]!=0x72||fstat(f,&st)||st.st_size!=2304)return 6;
    if(fcntl(f,F_ADD_SEALS,F_SEAL_GROW)<0)return 7;
    errno=0;if(fallocate(f,0,0,4096)==0||errno!=EPERM)return 8;
    if(fstat(f,&st)||st.st_size!=2304||q[2303]!=0x72)return 9;
    if(munmap(p,2304)||munmap(q,2304)||close(f))return 10;
    f=memfd_create("truncate",MFD_CLOEXEC);
    if(f<0||ftruncate(f,2304)||fstat(f,&st)||st.st_size!=2304)return 11;
    p=mmap(NULL,2304,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);
    if(p==MAP_FAILED||p[0])return 12;
    if(munmap(p,2304)||close(f))return 13;
    puts("MEMFD_FALLOCATE_CURSOR_SHM_OK");
    return 0;
}
