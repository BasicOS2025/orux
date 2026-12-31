/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
/* Test the exact kernel source and injectable CPU steps, without accessing
 * PCI I/O. Unreferenced privileged routines are discarded at link time. */
#include "../src/rng.c"

static unsigned random_attempts,seed_attempts,random_successes,seed_successes;
static bool zero_success;
static bool fake_random(rng_cpu_word *word){
    ++random_attempts;
    if(!random_successes)return false;
    --random_successes;
    *word=zero_success?0:UINT32_C(0x12345678);
    return true;
}
static bool fake_seed(rng_cpu_word *word){
    ++seed_attempts;
    if(!seed_successes)return false;
    --seed_successes;
    *word=UINT32_C(0x89abcdef);
    return true;
}
static void reset_steps(void){
    random_attempts=seed_attempts=random_successes=seed_successes=0;
    zero_success=false;
}
static void expect_clear(const uint8_t *p,unsigned n){
    for(unsigned i=0;i<n;i++)assert(!p[i]);
}

static unsigned fast_calls,blocking_calls,ready_bytes,blocking_bytes;
static bool blocking_fails;
static struct used_ring fake_used;
static int fake_virtio_read(struct hwrng *rng,void *out,size_t size,bool wait){
    (void)rng;
    unsigned n=wait?blocking_bytes:ready_bytes;
    if(wait){++blocking_calls;if(blocking_fails)return -ENODEV;}
    else{++fast_calls;ready_bytes=0;}
    if(n>size)n=(unsigned)size;
    memset(out,wait?0x6c:0x39,n);
    return (int)n;
}
static struct hwrng fake_virtio={.read=fake_virtio_read};
static void reset_sources(unsigned native_features,bool virtio){
    cpu_rng_features=native_features;
    registered_rng=virtio?&fake_virtio:NULL;
    used=&fake_used;
    seen=fake_used.idx=0;
    fast_calls=blocking_calls=ready_bytes=blocking_bytes=0;
    blocking_fails=false;
}

int main(void){
    assert(!rng_cpu_seed_valid(false,1));
    assert(rng_cpu_seed_valid(true,1));
    assert(rng_cpu_seed_valid(true,0)==(sizeof(rng_cpu_word)==8));
    uint8_t data[2*sizeof(rng_cpu_word)+3];
    memset(data,0xaa,sizeof(data));
    reset_steps();
    assert(!rng_cpu_fill(0,data,sizeof(data),fake_random,fake_seed));
    assert(!random_attempts&&!seed_attempts);
    expect_clear(data,sizeof(data));

    reset_steps();
    random_successes=3;
    assert(rng_cpu_fill(RNG_CPU_RDRAND,data,sizeof(data),fake_random,fake_seed));
    assert(random_attempts==3&&!seed_attempts);
    assert(data[0]==0x78&&data[1]==0x56&&data[sizeof(data)-1]==0x34);

    reset_steps();
    seed_successes=3;
    assert(rng_cpu_fill(RNG_CPU_RDSEED,data,sizeof(data),fake_random,fake_seed));
    assert(!random_attempts&&seed_attempts==3);
    assert(data[0]==0xef&&data[1]==0xcd&&data[sizeof(data)-1]==0xab);

    reset_steps();
    seed_successes=1;
    assert(rng_cpu_fill(RNG_CPU_RDRAND|RNG_CPU_RDSEED,data,1,fake_random,fake_seed));
    assert(random_attempts==RNG_CPU_RETRIES&&seed_attempts==1&&data[0]==0xef);

    reset_steps();
    random_successes=1;
    assert(!rng_cpu_fill(RNG_CPU_RDRAND|RNG_CPU_RDSEED,data,sizeof(data),fake_random,fake_seed));
    assert(random_attempts==RNG_CPU_RETRIES+1&&seed_attempts==RNG_CPU_RETRIES);
    expect_clear(data,sizeof(data));

    reset_steps();
    random_successes=1;zero_success=true;
    assert(rng_cpu_fill(RNG_CPU_RDRAND,data,1,fake_random,fake_seed));
    assert(random_attempts==1&&!data[0]); /* zero is valid when CF is set */

    reset_sources(0,false);
    memset(data,0xaa,sizeof(data));
    assert(!rng_read(data,sizeof(data)));
    expect_clear(data,sizeof(data));
    assert(rng_read(data,0));

    reset_sources(0,true);
    blocking_bytes=sizeof(data);
    assert(rng_read(data,sizeof(data)));
    assert(!fast_calls&&blocking_calls==1&&data[0]==0x6c);

    reset_sources(0,true);
    blocking_bytes=2; /* partial host data must not be returned as complete */
    assert(!rng_read(data,sizeof(data)));
    expect_clear(data,sizeof(data));

    unsigned actual=rng_cpu_features();
    if(actual&RNG_CPU_RDRAND){
        reset_sources(actual,true);
        blocking_bytes=sizeof(data);
        assert(rng_read(data,sizeof(data)));
        assert(!fast_calls&&blocking_calls==1&&data[0]==0x6c);
        reset_sources(actual,true);
        blocking_fails=true;
        assert(rng_read(data,sizeof(data)));
        assert(!fast_calls&&blocking_calls==1);
        reset_sources(actual,false);
        uint8_t a[256],b[256];
        for(unsigned i=0;i<100;i++){
            assert(rng_read(a,sizeof(a))&&rng_read(b,sizeof(b)));
            assert(memcmp(a,b,sizeof(a))!=0);
        }
    }
    puts("RNG_CPU_POLICY_OK (CPUID native 256-byte reads if supported)");
    return 0;
}
