/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
enum { CHUNK=4*1024*1024, FILE_BYTES=32*1024*1024, PAGE=4096 };
static uint64_t millis(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
int main(void){
    unsigned char *buf=malloc(CHUNK);if(!buf)return 1;
    for(unsigned pass=0;pass<2;pass++){
        int fd=open("/usr/share/basicos-folio-probe.bin",O_RDONLY);if(fd<0)return 2;
        uint64_t start=millis(),hash=UINT64_C(14695981039346656037);
        unsigned calls=0;
        for(unsigned off=0;off<FILE_BYTES;off+=CHUNK){
            unsigned done=0;
            while(done<CHUNK){ssize_t n=read(fd,buf+done,CHUNK-done);if(n<=0)return 3;done+=(unsigned)n;calls++;}
            for(unsigned i=0;i<CHUNK;i+=PAGE){
                unsigned pn=(off+i)/PAGE;
                if(buf[i]!=(unsigned char)(pn*17+23)||buf[i+PAGE-1]!=(unsigned char)(pn*7+91))return 4;
                hash=(hash^buf[i])*UINT64_C(1099511628211);
                hash=(hash^buf[i+PAGE-1])*UINT64_C(1099511628211);
            }
        }
        uint64_t elapsed=millis()-start;
        if(read(fd,buf,1)!=0)return 5;
        close(fd);
        printf("BASICOS_DISK_FOLIO_PASS %u bytes=%u calls=%u elapsed_ms=%llu digest=%016llx\n",pass,FILE_BYTES,calls,(unsigned long long)elapsed,(unsigned long long)hash);
    }
    free(buf);puts("BASICOS_DISK_FOLIO_GUEST_OK");return 0;
}
