/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <time.h>
#ifndef CASE
#define CASE 0
#endif
enum {PAGE=4096, COUNT=12, N=COUNT*8};
static unsigned char *region(void){
 void *p=mmap(NULL,64u<<20,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 return p==MAP_FAILED||(uintptr_t)p<UINT64_C(0x100000000)?NULL:p;
}
static void pattern(unsigned char *p,size_t n){volatile unsigned char *v=p;for(size_t i=0;i<n;i++)v[i]=(unsigned char)(i*17+31);}
static int equal(const unsigned char *p,const unsigned char *q,size_t n){const volatile unsigned char *a=p,*b=q;for(size_t i=0;i<n;i++)if(a[i]!=b[i])return 0;return 1;}
static void copy(unsigned char *p,const unsigned char *q,size_t n){volatile unsigned char *a=p;const volatile unsigned char *b=q;for(size_t i=0;i<n;i++)a[i]=b[i];}
int main(void){
 unsigned char *a=region(),*b=region(), expected[128];
 if(!a||!b||mprotect(a,PAGE,PROT_READ|PROT_WRITE)||mprotect(b,PAGE,PROT_READ|PROT_WRITE)||
 mprotect(a+PAGE,PAGE,PROT_READ|PROT_WRITE)||mprotect(b+PAGE,PAGE,PROT_READ|PROT_WRITE))return 10;
 unsigned char *s=a+PAGE-3,*d=b+PAGE-5,*si=s,*di=d;
 size_t n=COUNT; int ok=0;
 pattern(s,N);pattern(d,N);copy(expected,s,N);
 printf("REP_SPAN_BEGIN case=%d\n",CASE);fflush(stdout);
 switch(CASE){
 case 0:
   __asm__ volatile("cld; rep movsq":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s+N&&di==d+N&&equal(d,expected,N);break;
 case 1:
   si=s+N-8;di=d+N-8;
   __asm__ volatile("std; rep movsq; cld":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s-8&&di==d-8&&equal(d,expected,N);break;
 case 2:{
   const uint64_t data=UINT64_C(0x8877665544332211);
   __asm__ volatile("cld; rep stosq":"+D"(di),"+c"(n):"a"(data):"memory","cc");
   volatile unsigned char *want=expected;for(size_t i=0;i<N;i++)want[i]=(unsigned char)(data>>(8*(i%8)));
   ok=n==0&&di==d+N&&equal(d,expected,N);break;}
 case 3:
   pattern(s,N+8);copy(expected,s,N+8);
   for(size_t i=N;i>0;i--)expected[i+7]=expected[i-1];
   si=s+N-8;di=s+N;
   __asm__ volatile("std; rep movsq; cld":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s-8&&di==s&&equal(s,expected,N+8);break;
 case 4:
   pattern(s,N+8);copy(expected,s,N+8);
   for(size_t i=0;i<N;i++)expected[i+8]=expected[i];
   di=s+8;
   __asm__ volatile("cld; rep movsq":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s+N&&di==s+N+8&&equal(s,expected,N+8);break;
 case 10:{
   enum {L=65536};
   for(unsigned i=2;i<=17;i++)if(mprotect(a+i*PAGE,PAGE,PROT_READ|PROT_WRITE)||mprotect(b+i*PAGE,PAGE,PROT_READ|PROT_WRITE))return 12;
   pattern(s,L);volatile unsigned char *out=d;for(size_t i=0;i<L;i++)out[i]=0xa5;
   n=L/8;
   __asm__ volatile("cld; rep movsq":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s+L&&di==d+L&&equal(d,s,L);break;}
 case 11:{
   enum {L=1024*1024};
   unsigned char *x=mmap(NULL,L,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
   unsigned char *y=mmap(NULL,L,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
   if(x==MAP_FAILED||y==MAP_FAILED)return 13;
   pattern(x,L);
   struct timespec t0,t1;clock_gettime(CLOCK_MONOTONIC,&t0);
   ok=1;for(unsigned k=0;k<8;k++){si=x;di=y;n=L/8;
    __asm__ volatile("cld; rep movsq":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
    if(n||si!=x+L||di!=y+L)ok=0;}
   clock_gettime(CLOCK_MONOTONIC,&t1);
   printf("REP_SPAN_BULK_COPY_NS %lld\n",(long long)(t1.tv_sec-t0.tv_sec)*1000000000LL+t1.tv_nsec-t0.tv_nsec);
   ok=ok&&equal(x,y,L);break;}
 case 12:{
   enum {L=1024*1024};unsigned char *y=mmap(NULL,L,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
   if(y==MAP_FAILED)return 14;
   struct timespec t0,t1;clock_gettime(CLOCK_MONOTONIC,&t0);ok=1;
   for(unsigned k=0;k<8;k++){di=y+L-1;n=L;
    __asm__ volatile("std; rep stosb; cld":"+D"(di),"+c"(n):"a"(0x5au):"memory","cc");
    if(n||di!=y-1)ok=0;}
   clock_gettime(CLOCK_MONOTONIC,&t1);
   printf("REP_SPAN_BULK_FILL_NS %lld\n",(long long)(t1.tv_sec-t0.tv_sec)*1000000000LL+t1.tv_nsec-t0.tv_nsec);
   {volatile unsigned char *q=y;for(size_t i=0;i<L;i++)if(q[i]!=0x5a)ok=0;}break;}
 case 5:
   if(mprotect(b+PAGE,PAGE,PROT_NONE))return 11;
   __asm__ volatile("cld; rep movsq":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   puts("REP_SPAN_PROTECTED_UNEXPECTED_SUCCESS");return 99;
 case 6:
   n=N;
   __asm__ volatile("cld; rep movsb":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s+N&&di==d+N&&equal(d,expected,N);break;
 case 7:
   n=N/2;
   __asm__ volatile("cld; rep movsw":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s+N&&di==d+N&&equal(d,expected,N);break;
 case 8:
   n=N/4;
   __asm__ volatile("cld; rep movsl":"+S"(si),"+D"(di),"+c"(n)::"memory","cc");
   ok=n==0&&si==s+N&&di==d+N&&equal(d,expected,N);break;
 case 9:
   n=N;di=d+N-1;
   __asm__ volatile("std; rep stosb; cld":"+D"(di),"+c"(n):"a"(0x5au):"memory","cc");
   {volatile unsigned char *v=expected;for(size_t i=0;i<N;i++)v[i]=0x5a;}
   ok=n==0&&di==d-1&&equal(d,expected,N);break;
 }
 printf("REP_SPAN_END case=%d pass=%d\n",CASE,ok);
 return ok?0:20;
}
