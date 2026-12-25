/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone x86_64 Multiboot benchmark, never a runtime service. */
#include <stdint.h>
#include <stddef.h>
#include "native_bytes.h"
#define N (4u*1024*1024+3u)
static unsigned char input[N+64] __attribute__((aligned(64)));
static unsigned char output[N+64] __attribute__((aligned(64)));
static inline void outb(unsigned port,unsigned char v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"((uint16_t)port));}
static inline unsigned char inb(unsigned port){unsigned char v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"((uint16_t)port));return v;}
static void serial_init(void){outb(0x3f9,0);outb(0x3fb,0x80);outb(0x3f8,1);outb(0x3f9,0);outb(0x3fb,3);outb(0x3fa,0xc7);outb(0x3fc,0x0b);}
static void put(char c){while(!(inb(0x3fd)&0x20)){}outb(0x3f8,c);}
static void str(const char *s){while(*s)put(*s++);}
static void hex(uint64_t n){for(int i=15;i>=0;--i)put("0123456789abcdef"[(n>>(4*i))&15]);}
static uint64_t ticks(void){uint32_t hi,lo;__asm__ volatile("lfence; rdtsc":"=a"(lo),"=d"(hi)::"memory");return ((uint64_t)hi<<32)|lo;}
static _Noreturn void fail(void){str("NATIVE_WIDE_FAILED\n");outb(0xf4,0x11);for(;;)__asm__ volatile("cli; hlt");}
static void check_copy(void){for(size_t i=0;i<N;i++)if(output[i+5]!=input[i+3])fail();if(output[4]!=0xCE||output[N+5]!=0xCE)fail();}
static void check_fill(unsigned char v){for(size_t i=0;i<N;i++)if(output[i+5]!=v)fail();if(output[4]!=0xCE||output[N+5]!=0xCE)fail();}
static void report(const char *kind,uint64_t a,uint64_t b){str(kind);str(" old=");hex(a);str(" wide=");hex(b);put('\n');}
void kernel_main(uintptr_t mb,uint32_t magic){(void)mb;(void)magic;serial_init();
 for(size_t i=0;i<N+64;i++)input[i]=(unsigned char)((i*17u)^(i>>7));
 native_fill_bytes(output,0xCE,N+64);
 for(unsigned r=0;r<4;r++){
   uint64_t a,b,t;
   if(r&1){t=ticks();for(unsigned k=0;k<12;k++)native_copy_wide(output+5,input+3,N);b=ticks()-t;check_copy();t=ticks();for(unsigned k=0;k<12;k++)native_copy_bytes(output+5,input+3,N);a=ticks()-t;}
   else {t=ticks();for(unsigned k=0;k<12;k++)native_copy_bytes(output+5,input+3,N);a=ticks()-t;check_copy();t=ticks();for(unsigned k=0;k<12;k++)native_copy_wide(output+5,input+3,N);b=ticks()-t;}
   check_copy();report("COPY",a,b);
   if(r&1){t=ticks();for(unsigned k=0;k<12;k++)native_fill_wide(output+5,(unsigned char)k,N);b=ticks()-t;check_fill(11);t=ticks();for(unsigned k=0;k<12;k++)native_fill_bytes(output+5,(int)k,N);a=ticks()-t;}
   else {t=ticks();for(unsigned k=0;k<12;k++)native_fill_bytes(output+5,(int)k,N);a=ticks()-t;check_fill(11);t=ticks();for(unsigned k=0;k<12;k++)native_fill_wide(output+5,(unsigned char)k,N);b=ticks()-t;}
   check_fill(11);report("FILL",a,b);
 }
 str("NATIVE_WIDE_BENCH_OK\n");outb(0xf4,0x10);
}
