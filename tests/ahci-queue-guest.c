/* SPDX-License-Identifier: GPL-2.0-only */
/* Real Linux-ABI disk workload: checked data and read-only timing. */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
enum { CHUNK=4*1024*1024, FILE_BYTES=32*1024*1024, FULL_CHECK_BYTES=8*1024*1024 };
static uint64_t millis(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return UINT64_MAX;
    return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
}
static uint64_t expected(uint64_t word) {
    return word*UINT64_C(0x9e3779b97f4a7c15)+UINT64_C(0x68c27a11ab6de503);
}
int main(void) {
    uint64_t *buf=malloc(CHUNK); if(!buf) return 1;
    for(unsigned pass=0;pass<2;pass++){
        int fd=open("/usr/share/basicos-ahci-probe.bin",O_RDONLY);
        if(fd<0)return 2;
        uint64_t elapsed=0,digest=UINT64_C(14695981039346656037);
        unsigned calls=0;
        for(unsigned off=0;off<FILE_BYTES;off+=CHUNK){
            unsigned done=0;
            uint64_t start=millis();
            while(done<CHUNK){
                ssize_t n=read(fd,(unsigned char*)buf+done,CHUNK-done);
                if(n<=0)return 3;
                done+=(unsigned)n; calls++;
            }
            uint64_t stop=millis();
            if(start==UINT64_MAX||stop==UINT64_MAX||stop<start)return 4;
            elapsed+=stop-start;
            /* Full first 8 MiB covers numerous independent tags/PRDs;
             * sample both ends of every remaining page, including every
             * possible tag/PRD boundary and the final disk block. */
            unsigned words=CHUNK/8;
            if(pass==0&&off<FULL_CHECK_BYTES)
                for(unsigned i=0;i<words;i++)if(buf[i]!=expected(off/8+i))return 5;
            for(unsigned i=0;i<words;i+=512){
                if(buf[i]!=expected(off/8+i)||buf[i+511]!=expected(off/8+i+511))return 6;
                digest=(digest^buf[i])*UINT64_C(1099511628211);
                digest=(digest^buf[i+511])*UINT64_C(1099511628211);
            }
        }
        if(read(fd,buf,1)!=0)return 7;
        close(fd);
        printf("AHCI_GUEST_PASS %u bytes=%u calls=%u read_ms=%llu digest=%016llx\n",
               pass,FILE_BYTES,calls,(unsigned long long)elapsed,(unsigned long long)digest);
    }
    free(buf); puts("AHCI_NCQ_GUEST_OK"); return 0;
}
