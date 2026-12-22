/* SPDX-License-Identifier: GPL-2.0-only */
#include "wayland.h"
enum { DISPLAY=1,REGISTRY,COMPOSITOR,SURFACE,REGION,SHM,POOL,BUFFER,CALLBACK,XDG_BASE,XDG_SURFACE,TOPLEVEL };
static void bytes(uint8_t *d,const uint8_t *s,size_t n) {while(n--) *d++=*s++;}
static void clear(void *p,size_t n) {uint8_t *d=p;while(n--) *d++=0;}
static uint32_t u32(const uint8_t *p) {return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put(uint8_t *p,uint32_t n) {for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(8*i));}
static size_t len(const char *s) {size_t n=0;while(s[n]) ++n;return n;}
static struct orux_wl_object *find(struct orux_wl *w,uint32_t id) {
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++) if (w->objects[i].id==id&&id) return &w->objects[i];
    return 0;
}
static struct orux_wl_object *create(struct orux_wl *w,uint32_t id,unsigned type) {
    if(id<2||id>=0xff000000u||find(w,id)) return 0;
    for(unsigned i=1;i<ORUX_WL_OBJECTS;i++) if(!w->objects[i].id) {
        clear(&w->objects[i],sizeof(w->objects[i])); w->objects[i].id=id; w->objects[i].type=(uint8_t)type; return &w->objects[i];
    }
    return 0;
}
void orux_wl_init(struct orux_wl *w) {
    clear(w,sizeof(*w)); w->objects[0].id=1; w->objects[0].type=DISPLAY;
}
static bool event(orux_wl_emit emit,void *ctx,uint32_t id,unsigned op,const uint8_t *args,unsigned size) {
    uint8_t out[128];
    if(size>sizeof(out)-8||size%4) return false;
    put(out,id); put(out+4,((size+8)<<16)|op); if(size) bytes(out+8,args,size);
    return emit(ctx,out,size+8);
}
static bool value(orux_wl_emit emit,void *ctx,uint32_t id,unsigned op,uint32_t v) {
    uint8_t p[4]; put(p,v); return event(emit,ctx,id,op,p,4);
}
static bool destroy(struct orux_wl_object *obj,orux_wl_emit emit,void *ctx) {
    uint32_t id=obj->id; clear(obj,sizeof(*obj)); return value(emit,ctx,1,1,id);
}
static const char *const globals[]={"wl_compositor","wl_shm","xdg_wm_base"};
static const unsigned types[]={COMPOSITOR,SHM,XDG_BASE};
static bool registry(orux_wl_emit emit,void *ctx,uint32_t id) {
    for(unsigned i=0;i<3;i++) {
        uint8_t p[48]={0}; size_t n=len(globals[i])+1; unsigned padded=(unsigned)(n+3)&~3u;
        put(p,i+1); put(p+4,(uint32_t)n); bytes(p+8,(const uint8_t *)globals[i],n); put(p+8+padded,1);
        if(!event(emit,ctx,id,0,p,12+padded)) return false;
    }
    return true;
}
static bool message(struct orux_wl *w,const uint8_t *p,unsigned n,orux_wl_emit emit,orux_wl_frame frame,void *ctx) {
    struct orux_wl_object *o=find(w,u32(p));
    if(!o) return false;
    unsigned op=u32(p+4)&65535; const uint8_t *a=p+8; unsigned argc=n-8;
    uint32_t id=argc>=4?u32(a):0;
    if(o->type==DISPLAY&&argc==4) {
        struct orux_wl_object *obj;
        if(op==0) {obj=create(w,id,CALLBACK); return obj&&value(emit,ctx,id,0,++w->serial)&&destroy(obj,emit,ctx);}
        if(op==1) return create(w,id,REGISTRY)&&registry(emit,ctx,id);
    } else if(o->type==REGISTRY&&op==0&&argc>=16) {
        unsigned g=id,sl=u32(a+4); if(g<1||g>3||!sl||sl>32) return false;
        unsigned padded=(sl+3)&~3u;
        if(argc!=16+padded||sl!=len(globals[g-1])+1||u32(a+8+padded)!=1) return false;
        for(unsigned i=0;i<sl;i++) if(a[8+i]!=(uint8_t)globals[g-1][i]) return false;
        uint32_t object_id=u32(a+12+padded);
        if(!create(w,object_id,types[g-1])) return false;
        return g!=2||(value(emit,ctx,object_id,0,0)&&value(emit,ctx,object_id,0,1));
    } else if(o->type==COMPOSITOR&&argc==4&&op<=1) {
        return create(w,id,op==0?SURFACE:REGION)!=0;
    } else if(o->type==REGION) {
        if(op==0&&!argc) return destroy(o,emit,ctx);
        return (op==1||op==2)&&argc==16;
    } else if(o->type==SHM&&op==0&&argc==8) {
        unsigned size=u32(a+4);
        if(!w->fd_pixels||!size||size>w->fd_size) return false;
        struct orux_wl_object *pool=create(w,id,POOL); if(!pool) return false;
        pool->pixels=w->fd_pixels;pool->capacity=size;w->fd_pixels=0;w->fd_size=0;return true;
    } else if(o->type==POOL) {
        if(op==1&&!argc) return destroy(o,emit,ctx);
        if(op==0&&argc==24) {
            unsigned off=u32(a+4),width=u32(a+8),height=u32(a+12),stride=u32(a+16),format=u32(a+20);
            if(!width||!height||width>4096||height>4096||stride<width*4u||format>1||
               off>o->capacity||stride>(o->capacity-off)/height) return false;
            struct orux_wl_object *b=create(w,id,BUFFER); if(!b) return false;
            b->pixels=o->pixels+off;b->width=width;b->height=height;b->stride=stride;b->capacity=o->capacity-off;return true;
        }
        /* Native memfd currently has immutable capacity after ftruncate. */
        if(op==2&&argc==4) return id==o->capacity;
    } else if(o->type==BUFFER&&op==0&&!argc) return destroy(o,emit,ctx);
    else if(o->type==SURFACE) {
        if(op==0&&!argc) return destroy(o,emit,ctx);
        if(op==1&&argc==12) {struct orux_wl_object *b=find(w,id); if(id&&(!b||b->type!=BUFFER)) return false;o->attached=id;return true;}
        if(op==2&&argc==16) return true;
        if(op==3&&argc==4) {if(o->callback||!create(w,id,CALLBACK)) return false;o->callback=id;return true;}
        if((op==4||op==5)&&argc==4) {struct orux_wl_object *r=find(w,id);return !id||(r&&r->type==REGION);}
        if(op==6&&!argc) {
            if(o->parent&&!o->configured) {
                struct orux_wl_object *xdg=find(w,o->parent); if(!xdg||!xdg->parent) return false;
                uint8_t cfg[12]={0}; put(cfg,800);put(cfg+4,600);
                if(!event(emit,ctx,xdg->parent,0,cfg,12)||!value(emit,ctx,xdg->id,0,++w->serial)) return false;
                o->configured=1;
            }
            if(o->attached) {
                struct orux_wl_object *b=find(w,o->attached);if(!b||b->type!=BUFFER) return false;
                if(frame) frame(ctx,b->pixels,b->width,b->height,b->stride);
                if(!event(emit,ctx,b->id,0,0,0)) return false;
                o->attached=0;
            }
            if(o->callback) {
                struct orux_wl_object *c=find(w,o->callback);o->callback=0;
                if(!c||!value(emit,ctx,c->id,0,++w->serial)||!destroy(c,emit,ctx)) return false;
            }
            return true;
        }
    } else if(o->type==XDG_BASE) {
        if(op==0&&!argc) return destroy(o,emit,ctx);
        if(op==2&&argc==8) {
            struct orux_wl_object *surf=find(w,u32(a+4));
            if(!surf||surf->type!=SURFACE||surf->parent) return false;
            struct orux_wl_object *xdg=create(w,id,XDG_SURFACE);if(!xdg)return false;
            xdg->attached=surf->id;surf->parent=id;return true;
        }
        if(op==3&&argc==4) return true;
    } else if(o->type==XDG_SURFACE) {
        if(op==0&&!argc) {struct orux_wl_object *s=find(w,o->attached);if(s)s->parent=0;return destroy(o,emit,ctx);}
        if(op==1&&argc==4&&!o->parent) {struct orux_wl_object *t=create(w,id,TOPLEVEL);if(!t)return false;t->parent=o->id;o->parent=id;return true;}
        if(op==3&&argc==16) return true;
        if(op==4&&argc==4) return id&&id<=w->serial;
    } else if(o->type==TOPLEVEL) {
        if(op==0&&!argc) {struct orux_wl_object *xdg=find(w,o->parent);if(xdg)xdg->parent=0;return destroy(o,emit,ctx);}
        if((op==2||op==3)&&argc>=8) {unsigned sl=id;return sl&&sl<=argc-4&&argc==4+((sl+3)&~3u)&&a[4+sl-1]==0;}
        if(op==1&&argc==4) return id==0||(find(w,id)&&find(w,id)->type==TOPLEVEL);
        if((op==7||op==8)&&argc==8) return true;
        if((op==9||op==10||op==12||op==13)&&!argc) return true;
    }
    return false;
}
bool orux_wl_feed(struct orux_wl *w,const uint8_t *data,size_t size,
                  const uint8_t *fd,size_t fd_size,orux_wl_emit emit,orux_wl_frame frame,void *ctx) {
    if(w->failed||size>ORUX_WL_WIRE-w->length||(fd&&w->fd_pixels)) return false;
    if(fd) {w->fd_pixels=fd;w->fd_size=fd_size;}
    bytes(w->pending+w->length,data,size);w->length+=(unsigned)size;
    while(w->length>=8) {
        unsigned n=u32(w->pending+4)>>16;
        if(n<8||n%4||n>ORUX_WL_WIRE) {w->failed=true;return false;}
        if(n>w->length) break;
        if(!message(w,w->pending,n,emit,frame,ctx)) {w->failed=true;return false;}
        w->length-=n;bytes(w->pending,w->pending+n,w->length);
    }
    return true;
}
