/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_APT_PLAN_H
#define BASICOS_APT_PLAN_H
#include <stdbool.h>
#include <stdint.h>
enum apt_plan_result { APT_PLAN_OK, APT_PLAN_INVALID, APT_PLAN_PRE_CYCLE, APT_PLAN_INSTALL_FAILED };
struct apt_plan_ops {
    void *context;
    bool (*provided)(void *,unsigned);
    bool (*valid)(void *,unsigned);
    /* 1: child, 0: end, -1: invalid/missing; cursor starts at zero. */
    int (*next)(void *,unsigned,bool,unsigned *,unsigned *);
    bool (*install)(void *,unsigned);
};
struct apt_plan {
    unsigned count,used;
    uint8_t *marks,*ready;
    uint16_t *order,*schedule;
    const struct apt_plan_ops *ops;
};
/* First collect the complete graph without writes. Ordinary Depends
   cycles are allowed because this installer unpacks files, not scripts. */
static inline bool apt_plan_collect(struct apt_plan *p,unsigned index){
    if(index>=p->count)return false;
    if(p->marks[index])return true;
    if(p->ops->provided(p->ops->context,index)){
        p->marks[index]=2;p->ready[index]=1;return true;
    }
    if(!p->ops->valid(p->ops->context,index))return false;
    p->marks[index]=1;
    for(unsigned group=0;group<2;++group){
        unsigned cursor=0,child;
        int result;
        while((result=p->ops->next(p->ops->context,index,group==0,&cursor,&child))>0)
            if(!apt_plan_collect(p,child))return false;
        if(result<0)return false;
    }
    p->marks[index]=2;p->order[p->used++]=(uint16_t)index;return true;
}
static inline enum apt_plan_result apt_plan_execute(struct apt_plan *p,unsigned target){
    if(!p->count||p->count>UINT16_MAX||!apt_plan_collect(p,target))return APT_PLAN_INVALID;
    /* Pre-Depends must precede unpacking. Compute the complete order before
       any installs; a true Pre-Depends cycle cannot partially modify disk. */
    unsigned scheduled=0;
    while(scheduled<p->used){
        bool progress=false;
        for(unsigned i=0;i<p->used;++i){
            unsigned n=p->order[i];
            if(p->ready[n])continue;
            unsigned cursor=0,child;int result;bool allowed=true;
            while((result=p->ops->next(p->ops->context,n,true,&cursor,&child))>0){
                if(child>=p->count)return APT_PLAN_INVALID;
                if(!p->ready[child])allowed=false;
            }
            if(result<0)return APT_PLAN_INVALID;
            if(!allowed)continue;
            p->ready[n]=1;p->schedule[scheduled++]=(uint16_t)n;progress=true;
        }
        if(!progress)return APT_PLAN_PRE_CYCLE;
    }
    for(unsigned i=0;i<scheduled;++i)
        if(!p->ops->install(p->ops->context,p->schedule[i]))return APT_PLAN_INSTALL_FAILED;
    return APT_PLAN_OK;
}
#endif
