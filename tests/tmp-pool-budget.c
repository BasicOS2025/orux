/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "../src/tmp-pool-budget.h"
int main(void){
    const size_t m=1024u*1024u;
    assert(orux_tmp_pool_reserve(0)==0);
    assert(orux_tmp_pool_reserve(12*m-1)==0);
    assert(orux_tmp_pool_reserve(12*m)==6*m);
    assert(orux_tmp_pool_reserve(64*m)==6*m);
    assert(orux_tmp_pool_reserve(256*m-1)==6*m);
    assert(orux_tmp_pool_reserve(256*m)==8*m);
    assert(orux_tmp_pool_reserve(512*m-1)==8*m);
    assert(orux_tmp_pool_reserve(512*m)==16*m);
    assert(orux_tmp_pool_reserve(1024*m-1)==16*m);
    assert(orux_tmp_pool_reserve(1024*m)==32*m);
    assert(orux_tmp_pool_reserve(2048*m-1)==32*m);
    assert(orux_tmp_pool_reserve(2048*m)==48*m);
    assert(orux_tmp_pool_reserve(SIZE_MAX)==48*m);
    puts("TMP_POOL_BUDGET_OK");
    return 0;
}
