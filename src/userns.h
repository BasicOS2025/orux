/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_USERNS_H
#define ORUX_USERNS_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define ORUX_NS_ADMIN (UINT32_C(1)<<21)
#define ORUX_NS_CHROOT (UINT32_C(1)<<18)
#define ORUX_NS_SUPPORTED (ORUX_NS_ADMIN|ORUX_NS_CHROOT)
struct orux_userns {
    unsigned depth;
    uint32_t parent_uid,parent_gid,uid,gid,effective,permitted,namespace_id,network_id;
    bool uid_mapped,gid_mapped,groups_denied,network_isolated;
};
static inline uint32_t orux_ns_id(const struct orux_userns *ns,bool group,uint32_t initial){
    if(!ns->depth)return initial;
    return group?(ns->gid_mapped?ns->gid:65534u):(ns->uid_mapped?ns->uid:65534u);
}
static inline int orux_ns_new(struct orux_userns *ns,uint32_t initial_uid,uint32_t initial_gid){
    if(ns->depth>=8)return -87;
    if(ns->depth&&(!ns->uid_mapped||!ns->gid_mapped))return -1;
    unsigned depth=ns->depth+1;
    uint32_t uid=orux_ns_id(ns,false,initial_uid),gid=orux_ns_id(ns,true,initial_gid);
    bool isolated=ns->network_isolated;uint32_t net=ns->network_id;
    *ns=(struct orux_userns){.depth=depth,.parent_uid=uid,.parent_gid=gid,
        .effective=ORUX_NS_SUPPORTED,.permitted=ORUX_NS_SUPPORTED,.network_isolated=isolated,.network_id=net};
    return 0;
}
static inline bool orux_ns_space(uint8_t ch){return ch==' '||ch=='\t'||ch=='\n'||ch=='\r';}
static inline int orux_ns_map(struct orux_userns *ns,bool group,const uint8_t *text,size_t n){
    if(!ns->depth||(group?(ns->gid_mapped||!ns->groups_denied):ns->uid_mapped))return -1;
    uint32_t v[3]={0};size_t i=0;
    for(unsigned k=0;k<3;k++){
        while(i<n&&orux_ns_space(text[i]))++i;
        if(i==n||text[i]<'0'||text[i]>'9')return -22;
        while(i<n&&text[i]>='0'&&text[i]<='9'){
            unsigned digit=text[i++]-'0';
            if(v[k]>(UINT32_MAX-digit)/10u)return -22;
            v[k]=v[k]*10u+digit;
        }
    }
    while(i<n&&orux_ns_space(text[i]))++i;
    if(i!=n||v[2]!=1||v[0]==UINT32_MAX)return -22;
    if(v[1]!=(group?ns->parent_gid:ns->parent_uid))return -1;
    if(group){ns->gid=v[0];ns->gid_mapped=true;}else{ns->uid=v[0];ns->uid_mapped=true;}
    return 0;
}
static inline int orux_ns_deny_groups(struct orux_userns *ns,const uint8_t *text,size_t n){
    if(!ns->depth||ns->gid_mapped)return -1;
    if(n<4||text[0]!='d'||text[1]!='e'||text[2]!='n'||text[3]!='y')return -22;
    for(size_t i=4;i<n;i++)if(!orux_ns_space(text[i]))return -22;
    ns->groups_denied=true;return 0;
}
static inline int orux_ns_caps(struct orux_userns *ns,uint32_t effective,uint32_t permitted){
    if((permitted&~ns->permitted)||(effective&~permitted))return -1;
    ns->effective=effective;ns->permitted=permitted;return 0;
}
static inline int orux_ns_newnet(struct orux_userns *ns){
    if(!ns->depth||!(ns->effective&ORUX_NS_ADMIN))return -1;
    ns->network_isolated=true;return 0;
}
#endif
