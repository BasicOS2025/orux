/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
static uint64_t millis(void){
    struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
int main(void){
    const char *positive[]={"/usr/share/X11/xkb/symbols/us","/usr/share/X11/xkb/symbols/tr","/usr/share/X11/xkb/types/complete","/usr/share/X11/xkb/compat/complete"};
    const char *negative[]={"/usr/share/X11/xkb/symbols/NoSuchBasicOSFile","/usr/share/X11/xkb/symbols/NoSuchBasicOSFile2","/usr/share/X11/xkb/types/NoSuchBasicOSFile","/usr/share/X11/xkb/compat/NoSuchBasicOSFile"};
    struct stat st;
    for(unsigned i=0;i<4;i++){if(access(positive[i],F_OK)||stat(positive[i],&st)||st.st_size<=0)return 2;if(access(negative[i],F_OK)!=-1||errno!=ENOENT)return 3;}
    uint64_t start=millis();
    for(unsigned i=0;i<512;i++){unsigned j=i&3;if(access(positive[j],F_OK)||stat(positive[j],&st)||st.st_size<=0)return 4;if(access(negative[j],F_OK)!=-1||errno!=ENOENT)return 5;}
    uint64_t elapsed=millis()-start;
    printf("BASICOS_FULL_PATH_GUEST_OK paths=1536 elapsed_ms=%llu\n",(unsigned long long)elapsed);
    return 0;
}
