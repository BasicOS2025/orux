/* SPDX-License-Identifier: GPL-2.0-only */
/* Full content digest (all 64-bit words), outside the timing benchmark. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
enum { CHUNK=4*1024*1024, FILE_BYTES=32*1024*1024 };
int main(void){
    uint64_t *buf=malloc(CHUNK);if(!buf)return 1;
    int fd=open("/usr/share/basicos-folio-probe.bin",O_RDONLY);if(fd<0)return 2;
    uint64_t hash=UINT64_C(14695981039346656037);
    for(unsigned off=0;off<FILE_BYTES;off+=CHUNK){
        unsigned done=0;
        while(done<CHUNK){ssize_t n=read(fd,(unsigned char*)buf+done,CHUNK-done);if(n<=0)return 3;done+=(unsigned)n;}
        for(unsigned i=0;i<CHUNK/8;i++)hash=(hash^buf[i])*UINT64_C(1099511628211);
    }
    if(read(fd,buf,1)!=0)return 4;
    close(fd);free(buf);
    printf("BASICOS_DISK_FULL_DIGEST %016llx\n",(unsigned long long)hash);
    return 0;
}
