/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_COW_BUDGET_H
#define BASICOS_COW_BUDGET_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Actual low growth and copy-on-write pages remain private physical RAM.
   Compact isolated zygote children measured about 21 MiB low growth and
   under 1 MiB copied pages. Prefer 32+8 MiB, with bounded pressure tiers
   28+4 and 24+4, rather than precommitting 64+16 MiB for every child.
   Ordinary pressure forks retain their original larger reservation. */
static inline bool orux_cow_budget(bool compact,unsigned pass,size_t *growth,size_t *pool){
    if(pass>=3||!growth||!pool)return false;
    if(compact){
        static const unsigned g[]={32,28,24},p[]={8,4,4};
        *growth=(size_t)g[pass]<<20;*pool=(size_t)p[pass]<<20;
    }else{
        static const unsigned g[]={96,32,16},p[]={64,64,16};
        *growth=(size_t)g[pass]<<20;*pool=(size_t)p[pass]<<20;
    }
    return true;
}
/* A non-namespaced zygote's ordinary SIGCHLD clone can take an
   independent COW snapshot as well. Do not change the namespaced
   zygote bootstrap: its next children need the ordinary split image. */
static inline bool orux_cow_bootstrap_eligible(bool zygote,bool namespaced,uint64_t flags,bool split,size_t private_used){
    return zygote&&!namespaced&&flags==UINT64_C(0x1200011)&&split&&
           private_used>=(128u<<20)&&private_used<=(192u<<20);
}
static inline bool orux_cow_bootstrap_budget(unsigned pass,size_t *growth,size_t *pool){
    if(pass>=3||!growth||!pool)return false;
    static const unsigned g[]={64,48,32},p[]={16,16,8};
    *growth=(size_t)g[pass]<<20;*pool=(size_t)p[pass]<<20;
    return true;
}
/* A previously safe nested snapshot is worth reusing before a full
   copy consumes the last supervisor headroom. Keep an additional
   192 MiB for two more ordinary compact renderers (observed 81 MiB each),
   while preferring a real retired/high arena when it can take the full
   copy. This is only a selection preference: the caller still validates
   the source snapshot and reserves every private byte. */
static inline bool orux_cow_reborrow_pressure(size_t room,size_t reserve,size_t preferred,
                                             bool retired,size_t high){
    if(retired||preferred<=high)return false;
    if(room<=reserve)return true;
    size_t available=room-reserve;
    return preferred>available||available-preferred<(192u<<20);
}
#endif
