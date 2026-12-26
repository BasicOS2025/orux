/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include "../src/compat/win_nls.h"
static unsigned alloc_calls,release_calls;
static size_t allocated;
static bool deny,corrupt;
void *win_nls_storage_allocate(size_t bytes){
    ++alloc_calls;
    if(deny){deny=false;return NULL;}
    void *p=aligned_alloc(4096,bytes);assert(p);allocated+=bytes;return p;
}
void win_nls_storage_release(void *data,size_t bytes){++release_calls;allocated-=bytes;free(data);}
size_t __real_unxz(const uint8_t *,size_t,uint8_t *,size_t);
size_t __wrap_unxz(const uint8_t *in,size_t n,uint8_t *out,size_t cap){
    if(corrupt){corrupt=false;return 0;}
    return __real_unxz(in,n,out,cap);
}
unsigned current_option(bool keyboard){(void)keyboard;return 0;}
uint32_t windows_locale_id(unsigned index){(void)index;return 0x0409;}
static const uint8_t *guest_read(void *context,uint64_t address,size_t bytes){
    (void)context;uint64_t end=address+bytes;if(!address||end<address)return NULL;return (const uint8_t*)(uintptr_t)address;
}
int main(void){
    const uint16_t first[]={'a',0x00e9},second[]={'A',0x00c9};
    struct win_guest guest={.read=guest_read,.word=8};
    uint64_t ordinal[]={(uintptr_t)first,2,(uintptr_t)second,2,1};uint32_t error=0;
    assert(!alloc_calls&&!allocated);
    deny=true;assert(!win_compare_string(&guest,ordinal,true,&error)&&error==8&&!allocated);
    corrupt=true;uint16_t c='a';assert(!win_nls_upper(&c)&&c=='a'&&!allocated&&release_calls==1);
    assert(win_nls_upper(&c)&&c=='A'&&allocated==3328*1024u);
    c=0x00e9;assert(win_nls_upper(&c)&&c==0x00c9&&alloc_calls==3);
    deny=true;assert(!win_compare_string(&guest,ordinal,true,&error)&&error==8&&allocated==3328*1024u);
    assert(win_compare_string(&guest,ordinal,true,&error)==2&&allocated==(3328+1024)*1024u);
    assert(win_compare_string(&guest,ordinal,true,&error)==2&&alloc_calls==5);
    ordinal[4]=0;assert(win_compare_string(&guest,ordinal,true,&error)==3&&alloc_calls==5);
    uint64_t linguistic[]={0x0409,1,(uintptr_t)first,2,(uintptr_t)second,2};
    assert(win_compare_string(&guest,linguistic,false,&error)==2&&alloc_calls==5);
    puts("WIN_NLS_LAZY_DATA_AND_WORKSPACE_OK");return 0;
}
