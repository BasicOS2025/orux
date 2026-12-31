/* SPDX-License-Identifier: GPL-2.0-only */
/* Optional non-asserting latency comparison. This reports host CPU/VM
 * acquisition cost, not whole-OS boot speed or entropy quality. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../src/rng_cpu.h"
static volatile uint8_t sink;
static bool old_rdrand32(uint8_t *data,unsigned size){
    unsigned offset=0;
    while(offset<size){
        uint32_t word=0;unsigned char valid=0;
        for(unsigned retry=0;retry<64&&!valid;retry++){
            __asm__ volatile("rdrand %0; setc %1":"=r"(word),"=qm"(valid)::"cc");
            if(!valid)__asm__ volatile("pause");
        }
        if(!valid){memset(data,0,size);return false;}
        unsigned n=size-offset<sizeof(word)?size-offset:sizeof(word);
        memcpy(data+offset,&word,n);offset+=n;
    }
    return true;
}
static double mono_ms(void){
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000.0+ts.tv_nsec/1000000.0;
}
int main(void){
    unsigned features=rng_cpu_features();
    if(!(features&RNG_CPU_RDRAND)){puts("RNG_BENCH_SKIPPED_NO_RDRAND");return 0;}
    uint8_t buf[256];
    for(unsigned round=0;round<5;round++){
        for(unsigned order=0;order<2;order++){
            bool native=(round+order)&1u;
            double start=mono_ms();
            for(unsigned i=0;i<10000;i++){
                bool ok=native?rng_cpu_fill(RNG_CPU_RDRAND,buf,sizeof(buf),rng_cpu_rdrand,rng_cpu_rdseed)
                              :old_rdrand32(buf,sizeof(buf));
                if(!ok)return 1;
                sink^=buf[i%sizeof(buf)];
            }
            printf("%s 10000 x 256 bytes: %.3f ms\n",native?"native-width":"32-bit baseline",mono_ms()-start);
        }
    }
    return 0;
}
