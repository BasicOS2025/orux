/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_INPUT_POLL_GATE_H
#define ORUX_INPUT_POLL_GATE_H
#include <stdbool.h>
#include <stdint.h>

/* Poll actual hardware at a bounded cadence. A clock failure always
 * permits the old immediate poll; no input event is discarded. */
struct input_poll_gate { uint64_t next_ms; bool boot; };
static inline bool input_poll_due(struct input_poll_gate *g,bool boot,
                                   bool clock_valid,uint64_t now){
    if(!clock_valid){g->next_ms=0;return true;}
    if(g->boot!=boot){g->boot=boot;g->next_ms=0;}
    if(g->next_ms&&now<g->next_ms)return false;
    unsigned interval=boot?4u:1u;
    g->next_ms=now<=UINT64_MAX-interval?now+interval:0;
    return true;
}
#endif
