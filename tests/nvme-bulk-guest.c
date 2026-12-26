/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
enum { FILE_BYTES=4*1024*1024, CHUNK=1024*1024 };
static uint64_t expected(uint64_t i){return i*UINT64_C(0x9e3779b97f4a7c15)+UINT64_C(0x123456789abcdef0);}
static uint64_t now(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return t.tv_sec*UINT64_C(1000)+t.tv_nsec/1000000;}
static int exact(int fd,unsigned char *p,size_t size){
    size_t n=0;while(n<size){ssize_t r=read(fd,p+n,size-n);if(r<=0)return 1;n+=(size_t)r;}return 0;
}
int main(void){
    unsigned char *buf=malloc(CHUNK);if(!buf)return 1;
    for(unsigned pass=0;pass<2;++pass){
        int fd=open("/usr/share/basicos-nvme-probe.bin",O_RDONLY);if(fd<0)return 2;
        uint64_t start=now(),io_ms=0;
        for(unsigned off=0;off<FILE_BYTES;off+=CHUNK){
            uint64_t before=now();if(exact(fd,buf,CHUNK))return 3;io_ms+=now()-before;
            for(unsigned i=0;i<CHUNK/8;++i)
                if(((uint64_t*)buf)[i]!=expected(off/8+i))return 4;
        }
        if(read(fd,buf,1)!=0)return 5;
        /* Odd offsets and lengths force partial-sector and tail handling. */
        static const unsigned offsets[]={1,511,513,4095,65539,262143,1048579,FILE_BYTES-8191};
        for(unsigned j=0;j<sizeof offsets/sizeof offsets[0];++j){
            unsigned off=offsets[j],size=8191;
            if(lseek(fd,off,SEEK_SET)!=off||exact(fd,buf,size))return 6;
            for(unsigned i=0;i<size;++i){
                unsigned pos=off+i;
                if(buf[i]!=(uint8_t)(expected(pos/8)>>(8*(pos%8))))return 7;
            }
        }
        close(fd);
        printf("NVME_GUEST_PASS %u bytes=%u sequential_io_ms=%llu total_ms=%llu\n",
            pass,FILE_BYTES,(unsigned long long)io_ms,(unsigned long long)(now()-start));
    }
    free(buf);puts("NVME_GUEST_DATA_INTEGRITY_OK");return 0;
}
