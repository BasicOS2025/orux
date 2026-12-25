/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdint.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
enum { BYTES=20*1024*1024 };
static const unsigned char immutable[BYTES] __attribute__((used,aligned(4096)))={[0]=0x51,[BYTES-1]=0x72};
static volatile unsigned data=0x11223344;
int main(void){
    const volatile unsigned char *p=immutable;
    for(unsigned n=0;n<2;n++){
        pid_t c=fork();if(c<0)return 1;
        if(!c){if(p[0]!=0x51||p[BYTES-1]!=0x72||data!=0x11223344)_exit(2);data=0xaabbccdd;_exit(0);}
        int st;if(waitpid(c,&st,0)!=c||!WIFEXITED(st)||WEXITSTATUS(st))return 3;
        if(data!=0x11223344||p[0]!=0x51||p[BYTES-1]!=0x72)return 4;
    }
    puts("BASICOS_SCRATCH_IMMUTABLE_ALIAS_OK");return 0;
}
