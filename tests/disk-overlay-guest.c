/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
enum { CHUNK=2*1024*1024 };
static uint64_t expected(uint64_t word){return word*UINT64_C(0x9e3779b97f4a7c15)+UINT64_C(0x68c27a11ab6de503);}
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static int read_at(int fd,void *out,unsigned n,off_t offset){
    if(lseek(fd,offset,SEEK_SET)!=offset)return -1;
    unsigned done=0;while(done<n){ssize_t got=read(fd,(char*)out+done,n-done);if(got<=0)return -1;done+=(unsigned)got;}return 0;
}
int main(void){
    uint64_t *buf=malloc(CHUNK);if(!buf)return 1;
    int fd=open("/usr/share/basicos-ahci-probe.bin",O_RDONLY);if(fd<0)return 2;
    uint64_t total=0,hash=UINT64_C(14695981039346656037);
    for(unsigned pass=0;pass<4;pass++){
        off_t start=(off_t)pass*CHUNK*2;
        for(unsigned i=4096;i<CHUNK;i+=8192){
            if(read_at(fd,buf,4096,start+i))return 3;
            for(unsigned j=0;j<4096/8;j++)if(buf[j]!=expected(((uint64_t)start+i)/8+j))return 4;
        }
        uint64_t t=ms();if(read_at(fd,buf,CHUNK,start))return 5;
        uint64_t elapsed=ms()-t;total+=elapsed;
        for(unsigned i=0;i<CHUNK/8;i++){
            if(buf[i]!=expected((uint64_t)start/8+i))return 6;
            hash=(hash^buf[i])*UINT64_C(1099511628211);
        }
        printf("DISK_OVERLAY_GUEST_PASS %u bytes=%u read_ms=%llu\n",pass,CHUNK,(unsigned long long)elapsed);
    }
    printf("DISK_OVERLAY_GUEST_OK total_ms=%llu hash=%016llx\n",(unsigned long long)total,(unsigned long long)hash);
    free(buf);close(fd);return 0;
}
