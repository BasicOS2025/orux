/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/cow-budget.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    size_t g,p;
    assert(orux_cow_budget(true,0,&g,&p)&&g==(32u<<20)&&p==(8u<<20));
    assert((41u<<20)+g+p==(81u<<20));
    assert(orux_cow_budget(true,1,&g,&p)&&g==(28u<<20)&&p==(4u<<20));
    assert(orux_cow_budget(true,2,&g,&p)&&g==(24u<<20)&&p==(4u<<20));
    assert(!orux_cow_budget(true,3,&g,&p));
    assert(orux_cow_budget(false,0,&g,&p)&&g==(96u<<20)&&p==(64u<<20));
    assert(orux_cow_budget(false,1,&g,&p)&&g==(32u<<20)&&p==(64u<<20));
    assert(orux_cow_budget(false,2,&g,&p)&&g==(16u<<20)&&p==(16u<<20));
    puts("COW_COMPACT_BUDGET_OK");return 0;
}
