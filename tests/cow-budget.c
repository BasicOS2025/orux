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
    assert(orux_cow_bootstrap_eligible(true,false,0x1200011,true,139u<<20));
    assert(!orux_cow_bootstrap_eligible(true,true,0x1200011,true,139u<<20));
    assert(!orux_cow_bootstrap_eligible(false,false,0x1200011,true,139u<<20));
    assert(!orux_cow_bootstrap_eligible(true,false,0x20000011,true,139u<<20));
    assert(!orux_cow_bootstrap_eligible(true,false,0x1200011,false,139u<<20));
    assert(!orux_cow_bootstrap_eligible(true,false,0x1200011,true,64u<<20));
    assert(orux_cow_bootstrap_budget(0,&g,&p)&&g==(64u<<20)&&p==(16u<<20));
    assert(orux_cow_bootstrap_budget(1,&g,&p)&&g==(48u<<20)&&p==(16u<<20));
    assert(orux_cow_bootstrap_budget(2,&g,&p)&&g==(32u<<20)&&p==(8u<<20));
    assert(!orux_cow_bootstrap_budget(3,&g,&p));
    /* V162 returned 64 MiB but its full 207 MiB copy used the gain.
       Prefer the verified snapshot before consuming the next renderer's
       headroom, even if the minimum full copy still fits. */
    assert(orux_cow_reborrow_pressure(271u<<20,64u<<20,215u<<20,false,0));
    assert(orux_cow_reborrow_pressure(470u<<20,64u<<20,215u<<20,false,0));
    assert(!orux_cow_reborrow_pressure(471u<<20,64u<<20,215u<<20,false,0));
    assert(orux_cow_reborrow_pressure(463u<<20,64u<<20,215u<<20,false,0));
    assert(!orux_cow_reborrow_pressure(600u<<20,64u<<20,215u<<20,false,0));
    assert(!orux_cow_reborrow_pressure(271u<<20,64u<<20,215u<<20,true,0));
    assert(!orux_cow_reborrow_pressure(271u<<20,64u<<20,215u<<20,false,215u<<20));
    assert(orux_cow_reborrow_pressure(64u<<20,64u<<20,215u<<20,false,0));
    puts("COW_REBORROW_HEADROOM_OK");
    puts("COW_COMPACT_BUDGET_OK");puts("COW_BOOTSTRAP_BUDGET_OK");return 0;
}
