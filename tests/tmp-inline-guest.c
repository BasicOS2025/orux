/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <unistd.h>

enum { FILES=32, PAGES=128, BUFFER=12289 };
static unsigned char written[BUFFER],read_back[BUFFER];
int main(void){
    char path[64];struct stat st;
    for(unsigned cycle=0;cycle<3;cycle++){
        for(unsigned i=0;i<FILES;i++){
            snprintf(path,sizeof path,"/tmp/basicos-inline-%u",i);
            int fd=open(path,O_CREAT|O_EXCL|O_RDWR,0600);if(fd<0)return 1;
            size_t len=i%4==0?4095:i%4==1?4096:i%4==2?4097:BUFFER;
            for(size_t j=0;j<len;j++)written[j]=(unsigned char)(j+17*i+cycle);
            if(write(fd,written,len)!=(ssize_t)len||fstat(fd,&st)||st.st_size!=(off_t)len||close(fd))return 2;
        }
        for(unsigned i=0;i<FILES;i++){
            snprintf(path,sizeof path,"/tmp/basicos-inline-%u",i);
            int fd=open(path,O_RDONLY);if(fd<0)return 3;
            size_t len=i%4==0?4095:i%4==1?4096:i%4==2?4097:BUFFER;
            if(unlink(path)||read(fd,read_back,len)!=(ssize_t)len)return 4;
            for(size_t j=0;j<len;j++)if(read_back[j]!=(unsigned char)(j+17*i+cycle))return 5;
            if(close(fd))return 6;
        }
    }
    void *maps[PAGES];
    for(unsigned i=0;i<PAGES;i++){
        maps[i]=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if(maps[i]==MAP_FAILED)return 7;
        *(unsigned char *)maps[i]=(unsigned char)i;
        if(i%2&&mprotect(maps[i],4096,PROT_READ))return 8;
    }
    struct sysinfo before,after;
    if(sysinfo(&before))return 9;
    size_t first=0;
    for(unsigned i=0;i<12;i++){
        int fd=open("/proc/self/maps",O_RDONLY);if(fd<0)return 10;
        size_t count=0;ssize_t n;
        while((n=read(fd,read_back,sizeof read_back))>0)count+=(size_t)n;
        if(n<0||close(fd)||count<=4096)return 11;
        if(i==0)first=count;else if(count!=first)return 12;
    }
    if(sysinfo(&after)||after.freeram!=before.freeram)return 13;
    for(unsigned i=0;i<PAGES;i++)if(*(unsigned char *)maps[i]!=(unsigned char)i||munmap(maps[i],4096))return 14;
    printf("BASICOS_TMP_INLINE_REUSE_OK maps_bytes=%zu arena_gap_stable=%lu\n",first,before.freeram);
    return 0;
}
