/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/ui_window.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    struct ui_window_registry r={0};
    assert(uiw_active(&r)<0&&!uiw_activate(&r,1,9));
    int a=uiw_present(&r,1,9),b=uiw_present(&r,2,9),c=uiw_present(&r,1,10);
    assert(a>=0&&b>=0&&c>=0&&a!=b&&b!=c&&uiw_active(&r)==c);
    /* A background animation and same surface ID on two clients do not steal focus. */
    assert(uiw_present(&r,1,9)==a&&uiw_present(&r,2,9)==b&&uiw_active(&r)==c);
    assert(uiw_activate(&r,2,9)&&uiw_active(&r)==b);
    assert(uiw_remove(&r,2,9)&&uiw_active(&r)==c&&uiw_find(&r,1,9)==a);
    uiw_drop_client(&r,1);assert(!r.count&&uiw_active(&r)<0);
    for(unsigned i=0;i<UI_WINDOW_SLOTS;i++)assert(uiw_present(&r,i+1,7)>=0);
    assert(uiw_present(&r,99,7)<0&&r.count==UI_WINDOW_SLOTS);
    int old=uiw_find(&r,UI_WINDOW_SLOTS,7);assert(uiw_remove(&r,UI_WINDOW_SLOTS,7));
    assert(uiw_present(&r,99,7)==old&&uiw_find(&r,UI_WINDOW_SLOTS,7)<0&&uiw_active(&r)==old);
    assert(uiw_remove(&r,99,7)&&uiw_active(&r)==uiw_find(&r,UI_WINDOW_SLOTS-1,7));
    struct ui_window_registry q={0};unsigned client=0,surface=0;
    assert(uiw_present(&q,1,1)>=0&&uiw_present(&q,2,2)>=0);
    assert(uiw_minimize(&q,2,2)&&uiw_active(&q)==uiw_find(&q,1,1));
    assert(uiw_cycle(&q,&client,&surface)&&client==2&&surface==2&&uiw_active(&q)==uiw_find(&q,2,2));
    assert(uiw_minimize(&q,1,1)&&uiw_minimize(&q,2,2)&&uiw_active(&q)<0);
    assert(uiw_cycle(&q,&client,&surface)&&client==2&&surface==2&&uiw_active(&q)>=0);
    puts("UI_NATIVE_WINDOW_REGISTRY_OK");return 0;
}
