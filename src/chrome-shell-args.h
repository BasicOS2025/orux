/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_CHROME_SHELL_ARGS_H
#define BASICOS_CHROME_SHELL_ARGS_H
#include <stddef.h>
#include <stdbool.h>
/* Keep the ordinary shell entry consistent with the real LXQt launcher.
   Never turn a normal URL into an unsandboxed/headless Chrome session.
   The shell tokenizer treats whitespace as an argument separator. */
static inline bool chrome_arg_prefix(const char* s,const char* prefix){
    while(*prefix){if(*s++!=*prefix++)return false;}return true;
}
static inline bool chrome_arg_token(const char *s){
    if(!*s)return false;
    while(*s){unsigned char c=(unsigned char)*s++;if(c<=32||c==127)return false;}
    return true;
}
static inline bool chrome_arg_append(char *out,size_t cap,size_t *n,const char *s){
    while(*s){if(*n+1>=cap)return false;out[(*n)++]=*s++;}
    out[*n]=0;return true;
}
/* Credential-free explicit HTTP CONNECT proxy, never URL-derived.
   Accept a hostname/IPv4 plus optional valid port and one terminal slash;
   the produced Chromium switch contains no whitespace or URL credentials. */
static inline bool chrome_configured_proxy_arg(const char *proxy,char *out,size_t cap){
    if(!proxy||!out||!cap||!chrome_arg_token(proxy)||!chrome_arg_prefix(proxy,"http://"))return false;
    const char *host=proxy+7,*p=host;
    while((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='.'||*p=='-')++p;
    if(p==host||p-host>=128)return false;
    if(*p==':'){
        unsigned port=0;const char *digits=++p;
        while(*p>='0'&&*p<='9'){
            port=port*10u+(unsigned)(*p++-'0');if(port>65535u)return false;
        }
        if(p==digits||!port)return false;
    }
    const char *end=p;
    if(*p=='/')++p;
    if(*p)return false;
    size_t n=0;
    if(!chrome_arg_append(out,cap,&n,"--proxy-server="))return false;
    while(proxy<end){if(n+1>=cap)return false;out[n++]=*proxy++;}
    out[n]=0;return true;
}
static inline bool chrome_shell_args(const char *argument,const char *proxy,char *out,size_t cap){
    static const char flags[]="--ui-toolkit=qt --qt-version=5 --ozone-platform=wayland --disable-gpu "
        "--disable-dev-shm-usage --disable-background-networking --disable-component-update --no-first-run "
        "--disable-default-apps --renderer-process-limit=1 --site-per-process "
        "--disable-features=SpareRendererForSitePerProcess,OptimizationHints,MediaRouter,OptimizationGuideOnDeviceModel,WebUIOmniboxFullPopup "
        "--disable-quic --ipc-connection-timeout=1800 --enable-logging=stderr ";
    if(!argument||!out||!cap)return false;
    const char *url=*argument?argument:"about:blank";
    bool blank=chrome_arg_prefix(url,"about:blank")&&url[11]==0;
    if(!blank&&(!chrome_arg_token(url)||(!chrome_arg_prefix(url,"https://")&&!chrome_arg_prefix(url,"http://"))))return false;
    size_t n=0;
    if(!chrome_arg_append(out,cap,&n,flags))return false;
    if(proxy){
        char flag[192];
        if(!chrome_configured_proxy_arg(proxy,flag,sizeof flag)||
           !chrome_arg_append(out,cap,&n,flag)||!chrome_arg_append(out,cap,&n," "))return false;
    }
    return chrome_arg_append(out,cap,&n,url);
}
#endif
