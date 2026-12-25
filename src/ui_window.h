/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_UI_WINDOW_H
#define BASICOS_UI_WINDOW_H
#include <stdbool.h>
#include <stdint.h>
/* Fixed, independent frame slots. MRU order changes only on first map or
   explicit activation, never on a background buffer commit. */
enum { UI_WINDOW_SLOTS=8 };
struct ui_window_key { unsigned client,surface; bool minimized;uint64_t token; };
struct ui_window_registry {
    struct ui_window_key keys[UI_WINDOW_SLOTS];
    unsigned order[UI_WINDOW_SLOTS],count;uint64_t next_token;
};
static inline int uiw_find(const struct ui_window_registry *r,unsigned client,unsigned surface){
    if(!client||!surface)return -1;
    for(unsigned i=0;i<UI_WINDOW_SLOTS;i++)
        if(r->keys[i].client==client&&r->keys[i].surface==surface)return (int)i;
    return -1;
}
static inline int uiw_active(const struct ui_window_registry *r){
    for(unsigned n=r->count;n>0;n--)if(!r->keys[r->order[n-1]].minimized)return (int)r->order[n-1];
    return -1;
}
static inline bool uiw_activate(struct ui_window_registry *r,unsigned client,unsigned surface){
    int slot=uiw_find(r,client,surface);
    if(slot<0)return false;
    unsigned pos=0;
    while(pos<r->count&&r->order[pos]!=(unsigned)slot)pos++;
    if(pos==r->count)return false;
    for(unsigned i=pos;i+1<r->count;i++)r->order[i]=r->order[i+1];
    r->order[r->count-1]=(unsigned)slot;
    r->keys[slot].minimized=false;
    return true;
}
static inline int uiw_present(struct ui_window_registry *r,unsigned client,unsigned surface){
    int slot=uiw_find(r,client,surface);
    if(slot>=0)return slot;
    if(!client||!surface||r->count==UI_WINDOW_SLOTS)return -1;
    for(unsigned i=0;i<UI_WINDOW_SLOTS;i++)if(!r->keys[i].client){
        if(++r->next_token==0)++r->next_token;
        r->keys[i]=(struct ui_window_key){client,surface,false,r->next_token};
        r->order[r->count++]=i;
        return (int)i;
    }
    return -1;
}
static inline bool uiw_minimize(struct ui_window_registry *r,unsigned client,unsigned surface){
    int slot=uiw_find(r,client,surface);
    if(slot<0)return false;
    r->keys[slot].minimized=true;return true;
}
static inline bool uiw_cycle(struct ui_window_registry *r,unsigned *client,unsigned *surface){
    int current=uiw_active(r);
    for(unsigned n=r->count;n>0;n--){
        unsigned slot=r->order[n-1];
        if((int)slot==current)continue;
        *client=r->keys[slot].client;*surface=r->keys[slot].surface;
        return uiw_activate(r,*client,*surface);
    }
    return false;
}
static inline bool uiw_remove(struct ui_window_registry *r,unsigned client,unsigned surface){
    int slot=uiw_find(r,client,surface);if(slot<0)return false;
    unsigned pos=0;
    while(pos<r->count&&r->order[pos]!=(unsigned)slot)pos++;
    if(pos==r->count)return false;
    for(unsigned i=pos;i+1<r->count;i++)r->order[i]=r->order[i+1];
    r->order[--r->count]=0;
    r->keys[slot]=(struct ui_window_key){0,0,false,0};
    return true;
}
static inline void uiw_drop_client(struct ui_window_registry *r,unsigned client){
    if(!client)return;
    for(unsigned i=0;i<UI_WINDOW_SLOTS;i++)if(r->keys[i].client==client)
        (void)uiw_remove(r,client,r->keys[i].surface);
}
#endif
