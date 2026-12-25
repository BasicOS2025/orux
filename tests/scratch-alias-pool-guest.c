/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
int main(void){
    const size_t bytes=520u*1024u*1024u,step=2u*1024u*1024u;
    unsigned char *p=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
    if(p==MAP_FAILED||(uintptr_t)p>=UINT64_C(1)<<32)return 1;
    for(size_t i=0;i<bytes;i+=step)p[i]=(unsigned char)(i/step+1);
    p[bytes-1]=0x77;
    for(unsigned round=0;round<3;round++){
        pid_t child=fork();if(child<0)return 2;
        if(!child){
            for(size_t i=0;i<bytes;i+=step)if(p[i]!=(unsigned char)(i/step+1))_exit(3);
            if(p[bytes-1]!=0x77)_exit(4);
            p[0]=0xa1;p[bytes/2]=0xa2;p[bytes-1]=0xa3;
            if(p[0]!=0xa1||p[bytes/2]!=0xa2||p[bytes-1]!=0xa3)_exit(5);
            _exit(0);
        }
        int st;if(waitpid(child,&st,0)!=child||!WIFEXITED(st)||WEXITSTATUS(st))return 6;
        for(size_t i=0;i<bytes;i+=step)if(p[i]!=(unsigned char)(i/step+1))return 7;
        if(p[bytes-1]!=0x77)return 8;
    }
    if(munmap(p,bytes))return 9;
    puts("BASICOS_SCRATCH_ALIAS_ALLOC_REUSE_COW_OK");return 0;
}
