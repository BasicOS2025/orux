/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_TMP_POOL_BUDGET_H
#define BASICOS_TMP_POOL_BUDGET_H
#include <stddef.h>
/* On larger physical workspaces, preserve enough independent capacity for
   renderer metadata, temporary files and demand-allocated page tables even
   when the high process arena is fully committed. Only actual allocations
   touch these pages. The original small-workspace budgets are unchanged. */
static inline size_t orux_tmp_pool_reserve(size_t capacity){
    const size_t mib=1024u*1024u;
    if(capacity<12u*mib)return 0;
    if(capacity>=2048u*mib)return 48u*mib;
    if(capacity>=1024u*mib)return 32u*mib;
    if(capacity>=512u*mib)return 16u*mib;
    if(capacity>=256u*mib)return 8u*mib;
    return 6u*mib;
}
#endif
