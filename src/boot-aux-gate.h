/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASIC_OS_BOOT_AUX_GATE_H
#define BASIC_OS_BOOT_AUX_GATE_H
#include <stdbool.h>
#include <stdint.h>
struct boot_aux_gate {uint64_t deadline;bool started,extended,released;};
/* After the watchdog releases an optional module, it still receives a
 * normal 4K-instruction slice each round, but does not compete with the
 * 32K critical boot slices until the real desktop is ready. */
static inline bool boot_aux_long_quantum(bool loading,bool auxiliary){
    return loading&&!auxiliary;
}
static inline uint64_t boot_aux_deadline(uint64_t now,uint64_t delta){
    return now>UINT64_MAX-delta?UINT64_MAX:now+delta;
}
/* The watchdog belongs to the optional service being deferred, not the
   earlier bootstrap time. If the clock fails or the deadline expires,
   release once and do not re-arm until the next boot. */
static inline bool boot_aux_hold(struct boot_aux_gate *gate,bool loading,bool has_aux,
                                 bool clock_valid,uint64_t now,bool progress){
    if(!loading){*gate=(struct boot_aux_gate){0};return false;}
    if(gate->released)return false;
    if(!clock_valid){gate->released=true;return false;}
    if(!gate->started){
        if(!has_aux)return false;
        gate->started=true;
        gate->deadline=boot_aux_deadline(now,45000);
    }
    if(now>=gate->deadline){gate->released=true;return false;}
    if(progress&&!gate->extended){
        gate->deadline=boot_aux_deadline(gate->deadline,15000);
        gate->extended=true;
    }
    return true;
}
#endif
