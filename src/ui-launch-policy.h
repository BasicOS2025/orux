/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_UI_LAUNCH_POLICY_H
#define BASICOS_UI_LAUNCH_POLICY_H
#include <stdbool.h>
#include <stdint.h>
struct ui_launch_credit { uint32_t click_ms,exec_ms; uint64_t baseline; unsigned phase; bool connected; };
static inline bool ui_launch_valid(const struct ui_launch_credit *c,uint32_t now,uint64_t retired){
    if(!c->phase||retired<c->baseline)return false;
    uint32_t age=now-(c->phase==3?c->exec_ms:c->click_ms);
    return age<(c->phase==3?120000u:60000u)&&retired-c->baseline<(c->phase==3?UINT64_C(256000000):UINT64_C(32000000));
}
static inline void ui_launch_mark(struct ui_launch_credit *c,uint32_t now,uint64_t retired){
    *c=(struct ui_launch_credit){.click_ms=now,.baseline=retired,.phase=1};
}
static inline struct ui_launch_credit ui_launch_fork(const struct ui_launch_credit *p,uint32_t now,uint64_t retired){
    if(p->phase!=1||!ui_launch_valid(p,now,retired))return (struct ui_launch_credit){0};
    return (struct ui_launch_credit){.click_ms=p->click_ms,.phase=2};
}
static inline void ui_launch_exec(struct ui_launch_credit *c,uint32_t now,uint64_t retired){
    if(c->phase==2&&ui_launch_valid(c,now,retired)){
        c->phase=3;c->exec_ms=now;c->baseline=retired;c->connected=false;
    }else if(c->phase!=3||!ui_launch_valid(c,now,retired))*c=(struct ui_launch_credit){0};
}
#endif
