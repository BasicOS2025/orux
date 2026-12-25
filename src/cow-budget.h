/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_COW_BUDGET_H
#define BASICOS_COW_BUDGET_H
#include <stdbool.h>
#include <stddef.h>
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
#endif
