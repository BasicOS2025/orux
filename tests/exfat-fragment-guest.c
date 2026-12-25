/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#define CLUSTER 8192u
#define RUN 256u
#define SIZE (1024u*CLUSTER)
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))exit(2);return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static unsigned char value(unsigned off){const unsigned r[]={0,2,1,3};unsigned c=off/CLUSTER,j=off%CLUSTER;unsigned physical=r[c/RUN]*RUN+c%RUN;return (unsigned char)(physical*17+(j>>3)*31+j*5);}
int main(void){
 unsigned char *p=malloc(2u<<20);if(!p)return 1;
 int fd=open("/apps/fixture.bin",O_RDONLY);if(fd<0){perror("open");return 2;}
 uint64_t begin=ms();unsigned sum=0;
 for(unsigned at=0;at<SIZE;at+=2u<<20){
  unsigned done=0;while(done<(2u<<20)){ssize_t n=read(fd,p+done,(2u<<20)-done);if(n<=0)return 3;done+=(unsigned)n;}
  for(unsigned i=0;i<(2u<<20);i+=CLUSTER){if(p[i]!=value(at+i)||p[i+CLUSTER-1]!=value(at+i+CLUSTER-1))return 4;sum+=p[i]+p[i+CLUSTER-1];}
 }
 if(read(fd,p,1)!=0)return 5;
 printf("BASICOS_FRAGMENT_GUEST_SCAN bytes=%u ms=%llu sum=%u\n",SIZE,(unsigned long long)(ms()-begin),sum);
 for(unsigned i=0;i<64;i++){
  unsigned at=(RUN*CLUSTER)-(i*17+1);if(lseek(fd,at,SEEK_SET)!=(off_t)at)return 6;
  unsigned n=0;while(n<4096){ssize_t b=read(fd,p+n,4096-n);if(b<=0)return 7;n+=(unsigned)b;}
  for(unsigned j=0;j<n;j++)if(p[j]!=value(at+j))return 8;
 }
 close(fd);free(p);puts("BASICOS_FRAGMENT_GUEST_OK");return 0;
}
