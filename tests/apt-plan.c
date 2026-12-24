/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/apt-plan.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct graph {int pre[3],dep[3];bool have[3];unsigned installed[3],n;};
static bool provided(void *c,unsigned n){return ((struct graph *)c)->have[n];}
static bool valid(void *c,unsigned n){(void)c;(void)n;return true;}
static int next(void *c,unsigned n,bool pre,unsigned *cursor,unsigned *child){
    struct graph *g=c;if((*cursor)++)return 0;
    int v=pre?g->pre[n]:g->dep[n];if(v<0)return 0;
    if(v>=3)return -1;
    *child=(unsigned)v;return 1;
}
static bool install(void *c,unsigned n){struct graph *g=c;g->installed[g->n++]=n;return true;}
static enum apt_plan_result run(struct graph *g){
    uint8_t marks[3]={0},ready[3]={0};uint16_t order[3],schedule[3];
    const struct apt_plan_ops ops={g,provided,valid,next,install};
    struct apt_plan p={3,0,marks,ready,order,schedule,&ops};
    return apt_plan_execute(&p,0);
}
int main(void){
    struct graph g={.pre={-1,-1,-1},.dep={1,0,-1}};
    assert(run(&g)==APT_PLAN_OK&&g.n==2&&g.installed[0]==1&&g.installed[1]==0);
    g=(struct graph){.pre={-1,0,-1},.dep={1,-1,-1}};
    assert(run(&g)==APT_PLAN_OK&&g.n==2&&g.installed[0]==0&&g.installed[1]==1);
    g=(struct graph){.pre={1,0,-1},.dep={-1,-1,-1}};
    assert(run(&g)==APT_PLAN_PRE_CYCLE&&g.n==0);
    g=(struct graph){.pre={-1,-1,-1},.dep={1,3,-1}};
    assert(run(&g)==APT_PLAN_INVALID&&g.n==0);
    g=(struct graph){.pre={1,-1,-1},.dep={-1,-1,-1},.have={false,true,false}};
    assert(run(&g)==APT_PLAN_OK&&g.n==1&&g.installed[0]==0);
    puts("APT_PLAN_CYCLES_PREDEP_FAIL_CLOSED_OK");return 0;
}
