/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
enum { LENGTH=8*1024*1024,CHUNK=512*1024 };
static unsigned expected(unsigned i){return (i*17u+(i>>9)*13u+(i>>16)*5u)&255u;}
static uint64_t milliseconds(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))exit(8);return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
int main(void){
 int fd=open("/usr/share/basicos-ide-bulk-test.bin",O_RDONLY);
 unsigned char *bytes=malloc(LENGTH);if(fd<0||!bytes)return 1;
 uint64_t start=milliseconds();
 for(unsigned i=0;i<LENGTH;i+=CHUNK)if(pread(fd,bytes+i,CHUNK,i)!=CHUNK)return 2;
 uint64_t elapsed=milliseconds()-start;
 printf("NATIVE_IDE_BULK_READ_MS %llu\n",(unsigned long long)elapsed);
 for(unsigned i=0;i<LENGTH;i++)if(bytes[i]!=expected(i)){fprintf(stderr,"mismatch %u\n",i);return 3;}
 if(pread(fd,bytes,1025,131071)!=1025)return 4;
 for(unsigned i=0;i<1025;i++)if(bytes[i]!=expected(131071+i))return 5;
 close(fd);free(bytes);puts("NATIVE_IDE_BULK_BYTES_OK");return 0;
}
