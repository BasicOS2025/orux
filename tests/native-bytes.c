/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/native_bytes.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){
    enum { N=1024*1024, PAD=128 };
    unsigned char *a=malloc(N+PAD),*b=malloc(N+PAD),*ref=malloc(N+PAD);
    assert(a&&b&&ref);
    uint32_t rng=912123u;
    for(size_t i=0;i<N+PAD;i++){rng=rng*1664525u+1013904223u;a[i]=(unsigned char)(rng>>24);}
    for(unsigned i=0;i<2048;i++){
        rng=rng*1664525u+1013904223u;size_t n=i<128?i:rng%N;
        unsigned off=i%63,from=(i*13)%63;
        memset(b,0xA5,N+PAD);memset(ref,0xA5,N+PAD);
        assert(native_copy_bytes(b+off,a+from,n)==b+off);
        memcpy(ref+off,a+from,n);assert(!memcmp(b,ref,N+PAD));
        assert(native_fill_bytes(b+off,(int)i,n)==b+off);
        memset(ref+off,(int)i,n);assert(!memcmp(b,ref,N+PAD));
    }
    free(a);free(b);free(ref);puts("NATIVE_BYTE_COPY_FILL_OK 2048 aligned/unaligned ranges");
}
