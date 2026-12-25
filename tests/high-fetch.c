#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/wait.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static uint64_t ms(void){struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;}
typedef int (*codefn)(void);
static const uint8_t loop[]={0xb9,0x40,0x42,0x0f,0x00,0x31,0xc0,0x83,0xc0,0x01,0x83,0xe9,0x01,0x75,0xf8,0xc3};
static const uint8_t across[]={0xb8,0x2a,0,0,0,0xc3};
static int check_fault(unsigned char *p,int unmap){
    pid_t pid=fork();
    if(pid<0)return 1;
    if(pid==0){
        int rc=unmap?munmap(p+4096,4096):mprotect(p+4096,4096,PROT_READ);
        if(rc)_exit(97);
        (void)((codefn)(p+4094))();
        _exit(99);
    }
    int st=0;if(waitpid(pid,&st,0)!=pid)return 2;
    if(!WIFSIGNALED(st))return 3;
    return 0;
}
int main(void){
    unsigned char *p=mmap((void *)UINT64_C(0x10002000000),8192,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if(p==MAP_FAILED||(uintptr_t)p<UINT64_C(0x100000000)){perror("reserve high");return 1;}
    if(mprotect(p,8192,PROT_READ|PROT_WRITE))return 2;
    memcpy(p,loop,sizeof loop);memcpy(p+4094,across,sizeof across);
    if(mprotect(p,4096,PROT_READ|PROT_EXEC)||mprotect(p+4096,4096,PROT_READ|PROT_EXEC))return 3;
    codefn run=(codefn)p,cross=(codefn)(p+4094);
    uint64_t start=ms();
    int a=run(),b=run(),c=run();
    uint64_t elapsed=ms()-start;
    if(a!=1000000||b!=a||c!=a||cross()!=42)return 4;
    printf("HIGH_FETCH_BENCH_OK instructions=9000000 elapsed_ms=%llu cross=42\n",(unsigned long long)elapsed);
    fflush(stdout);
    if(check_fault(p,0)||cross()!=42)return 5;
    if(check_fault(p,1)||cross()!=42)return 6;
    if(munmap(p,8192))return 7;
    puts("HIGH_FETCH_PERMISSION_AND_UNMAP_OK");return 0;
}

