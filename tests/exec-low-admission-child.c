/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){
    const size_t n=8u<<20;unsigned char *p=malloc(n);
    if(!p)return 1;
    memset(p,0x5a,n);
    unsigned sum=0;for(size_t i=0;i<n;i+=4096)sum+=p[i];
    free(p);
    if(sum!=(n/4096)*0x5a)return 2;
    puts("BASICOS_EXEC_ADMISSION_CHILD_OK");return 0;
}
