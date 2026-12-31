/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone 32-bit diagnostic kernel; not the production RNG path.
   Executes the exact i386 helper natively, including the erratum policy. */
#include "../src/rng_cpu.h"
static unsigned attempts;
static bool failing_step(rng_cpu_word *word){
    ++attempts;
    *word=0;
    return rng_cpu_seed_valid(true,*word);
}
static bool passing_step(rng_cpu_word *word){
    ++attempts;
    *word=0x01234567;
    return rng_cpu_seed_valid(true,*word);
}
static void outb(uint16_t port,uint8_t value){
    __asm__ volatile("outb %0,%1"::"a"(value),"Nd"(port));
}
static uint8_t inb(uint16_t port){
    uint8_t value;
    __asm__ volatile("inb %1,%0":"=a"(value):"Nd"(port));
    return value;
}
static void print(const char *s){
    while(*s){
        for(unsigned i=0;i<100000&&(inb(0x3fd)&0x20)==0;i++)__asm__ volatile("pause");
        outb(0x3f8,(uint8_t)*s++);
    }
}
void kernel_main(uintptr_t mb,uint32_t magic){
    (void)mb;
    (void)magic;
    outb(0x3f9,0);outb(0x3fb,0x80);outb(0x3f8,1);
    outb(0x3f9,0);outb(0x3fb,3);outb(0x3fa,0xc7);outb(0x3fc,0x0b);
    uint8_t b[5]={1,2,3,4,5};
    unsigned result=0;
    if(sizeof(rng_cpu_word)!=4||rng_cpu_seed_valid(true,0)||rng_cpu_seed_valid(false,1))result=1;
    if(rng_cpu_fill(RNG_CPU_RDSEED,b,sizeof(b),failing_step,failing_step))result=2;
    if(attempts!=RNG_CPU_RETRIES||b[0]||b[1]||b[2]||b[3]||b[4])result=3;
    attempts=0;
    if(!rng_cpu_fill(RNG_CPU_RDSEED,b,sizeof(b),failing_step,passing_step))result=4;
    if(attempts!=2||b[0]!=0x67||b[1]!=0x45||b[2]!=0x23||b[3]!=0x01||b[4]!=0x67)result=5;
    unsigned features=rng_cpu_features();
    if(features&RNG_CPU_RDSEED){
        if(!rng_cpu_fill(RNG_CPU_RDSEED,b,sizeof(b),rng_cpu_rdrand,rng_cpu_rdseed))result=6;
        else print("RNG_CPU_32_RDSEED_OK\n");
    }
    if(result)print("RNG_CPU_32_FAIL\n");
    else print("RNG_CPU_32_ERRATUM_OK\n");
    outb(0xf4,result?0x11:0x10);
}
