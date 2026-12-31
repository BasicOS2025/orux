/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_RNG_CPU_H
#define BASICOS_RNG_CPU_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <cpuid.h>

/* Keep the 32-bit kernel on 32-bit instructions, and avoid two DRNG
   transactions per machine word on x86-64. */
typedef uintptr_t rng_cpu_word;
enum { RNG_CPU_RDRAND=1u, RNG_CPU_RDSEED=2u, RNG_CPU_RETRIES=64u };
typedef bool (*rng_cpu_step)(rng_cpu_word *word);

static inline unsigned rng_cpu_features(void){
    unsigned eax,ebx,ecx,edx,features=0;
    if(__get_cpuid(1,&eax,&ebx,&ecx,&edx)&&(ecx&(1u<<30)))
        features|=RNG_CPU_RDRAND;
    if(__get_cpuid_count(7,0,&eax,&ebx,&ecx,&edx)&&(ebx&(1u<<18)))
        features|=RNG_CPU_RDSEED;
    return features;
}

static inline bool rng_cpu_rdrand(rng_cpu_word *word){
    unsigned char valid;
    __asm__ volatile("rdrand %0; setc %1":"=r"(*word),"=qm"(valid)::"cc");
    return valid!=0;
}
/* AMD-SB-7055: 16/32-bit RDSEED on affected CPUs may report false
   success for zero. Using 64-bit RDSEED avoids the erratum; on a 32-bit
   build, retry zero regardless of vendor/model (including masked VMs). */
static inline bool rng_cpu_seed_valid(bool cf,rng_cpu_word word){
    return cf&&(sizeof(word)==8||word!=0);
}
static inline bool rng_cpu_rdseed(rng_cpu_word *word){
    unsigned char valid;
    __asm__ volatile("rdseed %0; setc %1":"=r"(*word),"=qm"(valid)::"cc");
    return rng_cpu_seed_valid(valid!=0,*word);
}

static inline void rng_cpu_clear(void *data,size_t size){
    volatile uint8_t *bytes=data;
    while(size--) *bytes++=0;
}

/* A retry is bounded; CF determines success, with the documented
   32-bit RDSEED zero-result erratum workaround above.
   Instructions are never issued when that CPUID feature is absent.
   RDSEED is a conditioned hardware entropy source; it is a fallback
   rather than the bulk path, because entropy generation is rate limited. */
static inline bool rng_cpu_fill(unsigned features,uint8_t *data,unsigned size,
        rng_cpu_step rdrand_step,rng_cpu_step rdseed_step){
    for(unsigned offset=0;offset<size;){
        rng_cpu_word word=0;
        bool valid=false;
        if(features&RNG_CPU_RDRAND)
            for(unsigned retry=0;retry<RNG_CPU_RETRIES&&!valid;retry++){
                valid=rdrand_step(&word);
                if(!valid)__asm__ volatile("pause");
            }
        if(!valid&&(features&RNG_CPU_RDSEED))
            for(unsigned retry=0;retry<RNG_CPU_RETRIES&&!valid;retry++){
                valid=rdseed_step(&word);
                if(!valid)__asm__ volatile("pause");
            }
        if(!valid){
            rng_cpu_clear(&word,sizeof(word));
            rng_cpu_clear(data,size);
            return false;
        }
        unsigned n=size-offset<sizeof(word)?size-offset:sizeof(word);
        for(unsigned i=0;i<n;i++) data[offset+i]=(uint8_t)(word>>(i*8));
        offset+=n;
        rng_cpu_clear(&word,sizeof(word));
    }
    return true;
}
#endif
