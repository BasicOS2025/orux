/* SPDX-License-Identifier: GPL-2.0-only */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
int main(void){
    void *lib=dlopen("/usr/lib/x86_64-linux-gnu/libxxhash.so.0",RTLD_NOW|RTLD_LOCAL);
    if(!lib){puts(dlerror());return 1;}
    uint64_t (*hash)(const void *,size_t,uint64_t)=dlsym(lib,"XXH64");
    if(!hash||hash("",0,0)!=UINT64_C(0xef46db3751d8e999))return 2;
    dlclose(lib);puts("APT_LIBRARY_ALIAS_OK");return 0;
}
