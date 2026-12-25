/* SPDX-License-Identifier: GPL-2.0-only */
/* Deterministic instruction/data read workload; guest monotonic time only. */
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
static volatile uint32_t table[4096];
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))exit(1);return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static uint32_t work(const volatile uint32_t *p){
 uint32_t s=0x13579bdfu,a=0;
 for(unsigned i=0;i<500000;i++){s=s*1664525u+1013904223u;unsigned n=(s>>8)&4095u;
  a=(a<<3)|(a>>29);a^=p[n]+p[(n+911)&4095u]+i;
  if(s&0x40000000u)a+=p[(a>>16)&4095u];else a^=p[(a>>4)&4095u];}
 return a;
}
int main(void){
 volatile uint32_t stacktab[4096];
 for(unsigned i=0;i<4096;i++)table[i]=stacktab[i]=(i*31337u)^(i<<19);
 uint64_t a=ms();uint32_t x=work(table);uint64_t b=ms();uint32_t y=work(stacktab);uint64_t c=ms();
 printf("NATIVE_LOW_READ_MS %llu %llu HASH %08x %08x\n",(unsigned long long)(b-a),(unsigned long long)(c-b),x,y);
 if(x!=y||x!=0x8e7244dbu)return 2;
 puts("NATIVE_LOW_READ_BENCH_OK");return 0;
}
