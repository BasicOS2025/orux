/* SPDX-License-Identifier: GPL-2.0-only */
#include "input-poll-gate.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    struct input_poll_gate g={0};
    assert(input_poll_due(&g,true,true,100));
    assert(!input_poll_due(&g,true,true,100));
    assert(!input_poll_due(&g,true,true,103));
    assert(input_poll_due(&g,true,true,104));
    /* Switching to the interactive desktop immediately admits input. */
    assert(input_poll_due(&g,false,true,104));
    assert(!input_poll_due(&g,false,true,104));
    assert(input_poll_due(&g,false,true,105));
    unsigned actual=0;
    for(unsigned ms=106;ms<206;ms++){
        for(unsigned i=0;i<1000;i++)actual+=input_poll_due(&g,false,true,ms);
    }
    assert(actual==100);
    assert(input_poll_due(&g,false,false,0));
    assert(input_poll_due(&g,false,true,205));
    assert(input_poll_due(&g,false,true,UINT64_MAX));
    puts("INPUT_POLL_GATE_OK");return 0;
}
