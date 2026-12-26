/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
enum { LENGTH=8*1024*1024,CHUNK=512*1024 };
static const char marker[]="/tmp/basicos-pata-dma-integrity";
static uint64_t expected(uint64_t i){return i*UINT64_C(0x9e3779b97f4a7c15)+UINT64_C(0x68c27a11ab6de503);}
static unsigned expected_byte(unsigned i){return (unsigned)(expected(i/8)>>((i%8)*8))&255u;}
static uint64_t milliseconds(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))exit(8);return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
int main(int argc,char **argv){
 struct stat st;
 if(argc==2&&!strcmp(argv[1],"persist")){
     if(stat(marker,&st)||!S_ISDIR(st.st_mode))return 11;
     /* Physical exFAT directory survived a power cycle. Guest per-session
      * ownership metadata is intentionally not persistent; no deletion. */
     puts("IDE_DMA_DIRECTORY_REBOOT_OK");return 0;
 }
 if(argc!=2||strcmp(argv[1],"create"))return 14;
 int fd=open("/usr/share/basicos-ide-bulk-test.bin",O_RDONLY);
 uint64_t *words=malloc(CHUNK);unsigned char *bytes=(unsigned char *)words;if(fd<0||!bytes)return 1;
 uint64_t elapsed=0,hash=UINT64_C(14695981039346656037);
 for(unsigned off=0;off<LENGTH;off+=CHUNK){
     unsigned done=0;
     uint64_t start=milliseconds();
     while(done<CHUNK){ssize_t n=read(fd,bytes+done,CHUNK-done);if(n<=0)return 2;done+=(unsigned)n;}
     elapsed+=milliseconds()-start;
     for(unsigned i=0;i<CHUNK/8;i++){
         if(words[i]!=expected(off/8+i)){fprintf(stderr,"mismatch %u\n",off+i*8);return 3;}
     }
     for(unsigned i=0;i<CHUNK/8;i+=512){
         hash=(hash^words[i])*UINT64_C(1099511628211);
         hash=(hash^words[i+511])*UINT64_C(1099511628211);
     }
 }
 printf("NATIVE_IDE_BULK_READ_MS %llu\n",(unsigned long long)elapsed);
 if(read(fd,bytes,1)!=0)return 15;
 if(pread(fd,bytes,1025,131071)!=1025)return 4;
 for(unsigned i=0;i<1025;i++)if(bytes[i]!=expected_byte(131071+i))return 5;
 close(fd);free(bytes);
 printf("NATIVE_IDE_BULK_BYTES_OK digest=%016llx\n",(unsigned long long)hash);
 errno=0;if(stat(marker,&st)!=-1||errno!=ENOENT)return 6;
 if(mkdir(marker,0700)||stat(marker,&st)||!S_ISDIR(st.st_mode))return 7;
 puts("IDE_DMA_DIRECTORY_CREATED_OK");return 0;
}
