/* SPDX-License-Identifier: GPL-2.0-only */
#include "wayland.h"
enum { DISPLAY=1,REGISTRY,COMPOSITOR,SURFACE,REGION,SHM,POOL,BUFFER,CALLBACK,XDG_BASE,XDG_SURFACE,TOPLEVEL,OUTPUT,LAYER_SHELL,LAYER_SURFACE,SEAT,POINTER,KEYBOARD };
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
        clear(&w->objects[i],sizeof(w->objects[i])); w->objects[i].id=id; w->objects[i].type=(uint8_t)type; w->objects[i].version=1; w->objects[i].scale=1; return &w->objects[i];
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
/* Core Wayland XML and wlr-layer-shell-unstable-v1.xml, versioned to implemented requests. */
static const char *const globals[]={"wl_compositor","wl_shm","xdg_wm_base","wl_output","zwlr_layer_shell_v1","wl_seat"};
static const unsigned types[]={COMPOSITOR,SHM,XDG_BASE,OUTPUT,LAYER_SHELL,SEAT};
static const unsigned versions[]={4,1,1,2,4,4};
static bool output_info(struct orux_wl_object *o,orux_wl_emit emit,void *ctx) {
    uint8_t g[48]={0},mode[16]={0};
    put(g+8,280);put(g+12,210);put(g+20,5);bytes(g+24,(const uint8_t *)"Orux",5);
    put(g+32,8);bytes(g+36,(const uint8_t *)"Virtual",8);
    put(mode,3);put(mode+4,800);put(mode+8,600);put(mode+12,60000);
    return event(emit,ctx,o->id,0,g,48)&&event(emit,ctx,o->id,1,mode,16)&&
        (o->version<2||(value(emit,ctx,o->id,3,1)&&event(emit,ctx,o->id,2,0,0)));
}
static unsigned bound(unsigned v,unsigned max) {return v&&v<max?v:max;}
static unsigned placement(int value,unsigned max) {
    if(value<0)return 0;
    if((unsigned)value>max)return max;
    return (unsigned)value;
}

static bool registry(struct orux_wl *w,orux_wl_emit emit,void *ctx,uint32_t id) {
    for(unsigned i=0;i<sizeof(types)/sizeof(*types);i++) {
        if(types[i]==SEAT&&!w->keymap_fd)continue;
        uint8_t p[48]={0}; size_t n=len(globals[i])+1; unsigned padded=(unsigned)(n+3)&~3u;
        put(p,i+1); put(p+4,(uint32_t)n); bytes(p+8,(const uint8_t *)globals[i],n); put(p+8+padded,versions[i]);
        if(!event(emit,ctx,id,0,p,12+padded)) return false;
    }
    return true;
}
void orux_wl_seat_enable(struct orux_wl *w,unsigned bytes_count,orux_wl_emit_fd fd){
    w->keymap_size=bytes_count;w->keymap_fd=bytes_count?fd:0;
}
static unsigned modifiers(const struct orux_wl *w){
    return ((w->keys[42]||w->keys[54])?1u:0u)|((w->keys[29]||w->keys[97])?4u:0u)|
           (w->keys[56]?8u:0u)|((w->keys[125]||w->keys[126])?64u:0u)|(w->keys[100]?128u:0u);
}
static bool keyboard_mods(struct orux_wl *w,struct orux_wl_object *k,orux_wl_emit emit,void *ctx){
    uint8_t p[20]={0};put(p,++w->serial);put(p+4,modifiers(w));put(p+12,w->locked_mods);
    return event(emit,ctx,k->id,4,p,20);
}
static bool keyboard_enter(struct orux_wl *w,struct orux_wl_object *k,orux_wl_emit emit,void *ctx){
    if(!w->focused)return true;
    uint8_t p[112]={0};unsigned n=0;put(p,++w->serial);put(p+4,w->focused);
    for(unsigned i=1;i<256&&n<24;i++)if(w->keys[i]){put(p+12+n*4,i);++n;}
    put(p+8,n*4);
    return event(emit,ctx,k->id,1,p,12+n*4)&&keyboard_mods(w,k,emit,ctx);
}
bool orux_wl_focus(struct orux_wl *w,uint32_t surface,orux_wl_emit emit,void *ctx){
    if(w->focused==surface)return true;
    uint32_t old=w->focused;w->focused=surface;
    if(old)for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==KEYBOARD){
        uint8_t p[8];put(p,++w->serial);put(p+4,old);
        if(!event(emit,ctx,w->objects[i].id,2,p,8))return false;
    }
    if(surface)for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==KEYBOARD)
        if(!keyboard_enter(w,&w->objects[i],emit,ctx))return false;
    return true;
}
bool orux_wl_key(struct orux_wl *w,unsigned key,bool down,uint32_t time,orux_wl_emit emit,void *ctx){
    if(!w->focused||key>=sizeof(w->keys)||!key)return false;
    bool any=false;for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)any|=w->objects[i].id&&w->objects[i].type==KEYBOARD;
    if(!any)return false;
    if(w->keys[key]==down)return true;
    unsigned prior=modifiers(w),locked=w->locked_mods;
    w->keys[key]=down;
    if(down&&key==58)w->locked_mods^=2u;
    if(down&&key==69)w->locked_mods^=16u;
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==KEYBOARD){
        uint8_t p[16];put(p,++w->serial);put(p+4,time);put(p+8,key);put(p+12,down?1u:0u);
        if(!event(emit,ctx,w->objects[i].id,3,p,16))return false;
        if((prior!=modifiers(w)||locked!=w->locked_mods)&&!keyboard_mods(w,&w->objects[i],emit,ctx))return false;
    }
    return true;
}
bool orux_wl_layer_keyboard(struct orux_wl *w,uint32_t surface){
    struct orux_wl_object *s=find(w,surface),*role=s&&s->parent?find(w,s->parent):NULL;
    return role&&role->type==LAYER_SURFACE&&role->keyboard_interactivity!=0;
}
bool orux_wl_pointer_surface(struct orux_wl *w,uint32_t surface,int x,int y,bool inside,unsigned buttons,uint32_t time,orux_wl_emit emit,void *ctx){
    uint32_t desired=inside?surface:0;
    if(w->buttons&&w->pointer_focus)desired=w->pointer_focus; /* implicit grab */
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==POINTER){
        uint32_t id=w->objects[i].id;uint8_t p[16];
        if(w->pointer_focus&&w->pointer_focus!=desired){put(p,++w->serial);put(p+4,w->pointer_focus);if(!event(emit,ctx,id,1,p,8))return false;}
        if(desired&&w->pointer_focus!=desired){put(p,++w->serial);put(p+4,desired);put(p+8,(uint32_t)(x*256));put(p+12,(uint32_t)(y*256));if(!event(emit,ctx,id,0,p,16))return false;}
        if(desired){put(p,time);put(p+4,(uint32_t)(x*256));put(p+8,(uint32_t)(y*256));if(!event(emit,ctx,id,2,p,12))return false;
            for(unsigned b=0;b<3;b++)if((buttons^w->buttons)&(1u<<b)){
                put(p,++w->serial);put(p+4,time);put(p+8,272+b);put(p+12,(buttons&(1u<<b))?1u:0u);
                if(!event(emit,ctx,id,3,p,16))return false;
            }
        }
    }
    w->pointer_focus=desired;w->buttons=desired?buttons:0;return desired!=0;
}
bool orux_wl_pointer(struct orux_wl *w,int x,int y,bool inside,unsigned buttons,uint32_t time,orux_wl_emit emit,void *ctx){
    return orux_wl_pointer_surface(w,w->focused,x,y,inside,buttons,time,emit,ctx);
}
static bool message(struct orux_wl *w,const uint8_t *p,unsigned n,orux_wl_emit emit,orux_wl_frame frame,void *ctx) {
    struct orux_wl_object *o=find(w,u32(p));
    if(!o) return false;
    unsigned op=u32(p+4)&65535; const uint8_t *a=p+8; unsigned argc=n-8;
    uint32_t id=argc>=4?u32(a):0;
    if(o->type==DISPLAY&&argc==4) {
        struct orux_wl_object *obj;
        if(op==0) {obj=create(w,id,CALLBACK); return obj&&value(emit,ctx,id,0,++w->serial)&&destroy(obj,emit,ctx);}
        if(op==1) return create(w,id,REGISTRY)&&registry(w,emit,ctx,id);
    } else if(o->type==REGISTRY&&op==0&&argc>=16) {
        unsigned g=id,sl=u32(a+4); if(g<1||g>sizeof(types)/sizeof(*types)||!sl||sl>32) return false;
        unsigned padded=(sl+3)&~3u;
        unsigned version=u32(a+8+padded);
        if(argc!=16+padded||sl!=len(globals[g-1])+1||!version||version>versions[g-1]) return false;
        for(unsigned i=0;i<sl;i++) if(a[8+i]!=(uint8_t)globals[g-1][i]) return false;
        uint32_t object_id=u32(a+12+padded);
        struct orux_wl_object *bound_object=create(w,object_id,types[g-1]);
        if(!bound_object) return false;
        bound_object->version=(uint8_t)version;
        if(bound_object->type==OUTPUT)return output_info(bound_object,emit,ctx);
        if(bound_object->type==SEAT){
            if(!w->keymap_fd||!value(emit,ctx,object_id,0,3))return false;
            uint8_t name[16]={0};put(name,6);bytes(name+4,(const uint8_t *)"seat0",6);
            return version<2||event(emit,ctx,object_id,1,name,12);
        }
        return g!=2||(value(emit,ctx,object_id,0,0)&&value(emit,ctx,object_id,0,1));
    } else if(o->type==SEAT&&argc==4&&op<=1){
        struct orux_wl_object *device=create(w,id,op==0?POINTER:KEYBOARD);
        if(!device)return false;
        device->version=o->version;device->parent=o->id;
        if(op==0)return true;
        uint8_t keymap[8],repeat[8];put(keymap,1);put(keymap+4,w->keymap_size);
        if(!w->keymap_fd(ctx)||!event(emit,ctx,id,0,keymap,8))return false;
        put(repeat,25);put(repeat+4,400);
        return (device->version<4||event(emit,ctx,id,5,repeat,8))&&keyboard_enter(w,device,emit,ctx);
    }else if(o->type==POINTER){
        if(op==1&&!argc&&o->version>=3)return destroy(o,emit,ctx);
        if(op==0&&argc==16){
            struct orux_wl_object *cursor=find(w,u32(a+4));
            if(!u32(a+4))return true;
            if(!cursor||cursor->type!=SURFACE||cursor->parent)return false;
            cursor->cursor_surface=1;return true;
        }
    }else if(o->type==KEYBOARD){
        if(op==0&&!argc&&o->version>=3)return destroy(o,emit,ctx);
    } else if(o->type==COMPOSITOR&&argc==4&&op<=1) {
        struct orux_wl_object *created=create(w,id,op==0?SURFACE:REGION);
        if(!created)return false;
        created->version=o->version;return true;
    } else if(o->type==REGION) {
        if(op==0&&!argc) return destroy(o,emit,ctx);
        return (op==1||op==2)&&argc==16;
    } else if(o->type==SHM&&op==0&&argc==8) {
        unsigned size=u32(a+4);
        if(!w->fd_count||!w->fds[0].pixels||!size||size>w->fds[0].size) return false;
        struct orux_wl_object *pool=create(w,id,POOL); if(!pool) return false;
        pool->pixels=w->fds[0].pixels;pool->capacity=size;
        for(unsigned i=1;i<w->fd_count;i++)w->fds[i-1]=w->fds[i];
        --w->fd_count;w->fds[w->fd_count]=(struct orux_wl_fd){0};return true;
    } else if(o->type==POOL) {
        if(op==1&&!argc) return destroy(o,emit,ctx);
        if(op==0&&argc==24) {
            unsigned off=u32(a+4),width=u32(a+8),height=u32(a+12),stride=u32(a+16),format=u32(a+20);
            if(!width||!height||width>4096||height>4096||stride<width*4u||format>1||
               off>o->capacity||stride>(o->capacity-off)/height) return false;
            struct orux_wl_object *b=create(w,id,BUFFER); if(!b) return false;
            b->pixels=o->pixels+off;b->width=width;b->height=height;b->stride=stride;b->capacity=o->capacity-off;b->format=format;return true;
        }
        /* Native memfd currently has immutable capacity after ftruncate. */
        if(op==2&&argc==4) return id==o->capacity;
    } else if(o->type==BUFFER&&op==0&&!argc) return destroy(o,emit,ctx);
    else if(o->type==SURFACE) {
        if(op==0&&!argc){if(w->focused==o->id&&!orux_wl_focus(w,0,emit,ctx))return false;return destroy(o,emit,ctx);}
        if(op==1&&argc==12) {struct orux_wl_object *b=find(w,id); if(id&&(!b||b->type!=BUFFER)) return false;o->attached=id;return true;}
        if(op==2&&argc==16) return true;
        if(op==3&&argc==4) {if(o->callback||!create(w,id,CALLBACK)) return false;o->callback=id;return true;}
        if((op==4||op==5)&&argc==4) {struct orux_wl_object *r=find(w,id);return !id||(r&&r->type==REGION);}
        if(op==6&&!argc) {
            struct orux_wl_object *role=o->parent?find(w,o->parent):0;
            bool layer=role&&role->type==LAYER_SURFACE;
            if(o->parent&&!o->configured) {
                if(!role)return false;
                uint8_t cfg[12]={0};
                if(layer) {
                    put(cfg,++w->serial);put(cfg+4,bound(role->width,800));put(cfg+8,bound(role->height,600));
                    role->callback=w->serial;
                    if(!event(emit,ctx,role->id,0,cfg,12))return false;
                } else {
                    if(role->type!=XDG_SURFACE||!role->parent)return false;
                    put(cfg,800);put(cfg+4,600);
                    if(!event(emit,ctx,role->parent,0,cfg,12)||!value(emit,ctx,role->id,0,++w->serial)) return false;
                }
                o->configured=1;
            }
            if(o->attached) {
                struct orux_wl_object *b=find(w,o->attached);if(!b||b->type!=BUFFER) return false;
                if(!o->entered) {
                    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++) if(w->objects[i].id&&w->objects[i].type==OUTPUT) {
                        if(!value(emit,ctx,o->id,0,w->objects[i].id))return false;
                        o->entered=1;break;
                    }
                }
                if(frame&&!o->cursor_surface) {
                    unsigned width=layer?bound(role->width,800):800,height=layer?bound(role->height,600):600;
                    unsigned x=0,y=0;
                    if(layer) {
                        int posx=(role->anchor&4)?role->margins[3]:(role->anchor&8)?(int)(800-width)-role->margins[1]:(int)(800-width)/2;
                        int posy=(role->anchor&1)?role->margins[0]:(role->anchor&2)?(int)(600-height)-role->margins[2]:(int)(600-height)/2;
                        x=placement(posx,800-width);y=placement(posy,600-height);
                    }
                    clear(w->frame_title,sizeof(w->frame_title));
                    if(!layer&&role&&role->type==XDG_SURFACE){
                        struct orux_wl_object *top=find(w,role->parent);
                        if(top)bytes((uint8_t *)w->frame_title,(const uint8_t *)top->title,sizeof(w->frame_title));
                    }
                    if(!layer&&role&&role->type==XDG_SURFACE&&!orux_wl_focus(w,o->id,emit,ctx))return false;
                    w->frame_surface=o->id;w->frame_layer=layer?role->layer:0;
                    frame(ctx,b->pixels,b->width,b->height,b->stride,x,y,width,height,layer,b->format==1);
                }
                if(!event(emit,ctx,b->id,0,0,0)) return false;
                o->attached=0;
            }
            if(o->callback) {
                struct orux_wl_object *c=find(w,o->callback);o->callback=0;
                if(!c||!value(emit,ctx,c->id,0,++w->serial)||!destroy(c,emit,ctx)) return false;
            }
            return true;
        }
        if(op==7&&argc==4&&o->version>=2)return id==0; /* normal transform */
        if(op==8&&argc==4&&o->version>=3&&id>=1&&id<=4){o->scale=id;return true;}
        if(op==9&&argc==16&&o->version>=4)return true;
    } else if(o->type==LAYER_SHELL&&op==1&&!argc&&o->version>=3) {
        return destroy(o,emit,ctx);
    } else if(o->type==LAYER_SHELL&&op==0&&argc>=24) {
        struct orux_wl_object *surface=find(w,u32(a+4));
        struct orux_wl_object *out=find(w,u32(a+8));
        uint32_t l=u32(a+12),sl=u32(a+16);
        if(!surface||surface->type!=SURFACE||surface->parent||l>3||
           (u32(a+8)&&(!out||out->type!=OUTPUT))||!sl||sl>128||argc!=20+((sl+3)&~3u)||a[20+sl-1])return false;
        struct orux_wl_object *role=create(w,id,LAYER_SURFACE);if(!role)return false;
        role->attached=surface->id;role->parent=u32(a+8);role->version=o->version;
        role->layer=l;surface->parent=id;return true;
    } else if(o->type==LAYER_SURFACE) {
        struct orux_wl_object *surface=find(w,o->attached);
        if(!surface||surface->type!=SURFACE)return false;
        if(op==0&&argc==8){o->width=id;o->height=u32(a+4);surface->configured=0;return true;}
        if(op==1&&argc==4&&id<=15){o->anchor=id;return true;}
        if(op==2&&argc==4){int32_t zone=(int32_t)id;if(zone< -1)return false;o->exclusive_zone=zone;return true;} /* workarea reservation is not yet applied */
        if(op==3&&argc==16){
            for(unsigned i=0;i<4;i++){int32_t m=(int32_t)u32(a+i*4);if(m< -4096||m>4096)return false;o->margins[i]=m;}
            return true;
        }
        /* v4 adds on-demand keyboard policy; it is stored even if no seat
           exists, in which case no keyboard events can be delivered. */
        if(op==4&&argc==4&&id<=(o->version>=4?2u:1u)){o->keyboard_interactivity=(uint8_t)id;return true;}
        if(op==8&&argc==4&&o->version>=2&&id<=3){o->layer=id;surface->configured=0;return true;}
        if(op==6&&argc==4)return id&&id==o->callback;
        if(op==7&&!argc){surface->parent=0;return destroy(o,emit,ctx);}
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
        if((op==2||op==3)&&argc>=8) {
            unsigned sl=id;if(!sl||sl>argc-4||argc!=4+((sl+3)&~3u)||a[4+sl-1])return false;
            if(op==2){unsigned count=sl-1;if(count>=sizeof(o->title))count=sizeof(o->title)-1;
                while(count&&(a[4+count]&0xc0)==0x80)--count;
                bytes((uint8_t *)o->title,a+4,count);o->title[count]=0;}
            return true;
        }
        if(op==1&&argc==4) return id==0||(find(w,id)&&find(w,id)->type==TOPLEVEL);
        if((op==7||op==8)&&argc==8) return true;
        if((op==9||op==10||op==12||op==13)&&!argc) return true;
    }
    return false;
}
bool orux_wl_feed_fds(struct orux_wl *w,const uint8_t *data,size_t size,
                       const struct orux_wl_fd *fds,unsigned count,orux_wl_emit emit,orux_wl_frame frame,void *ctx) {
    /* Stream ancillary descriptors are ordered independently of message byte
       boundaries; a single sendmsg may supply several future pool requests. */
    if(w->failed||size>ORUX_WL_WIRE-w->length||count>ORUX_WL_FDS-w->fd_count||(count&&!fds)) return false;
    for(unsigned i=0;i<count;i++)if(!fds[i].pixels||!fds[i].size)return false;
    for(unsigned i=0;i<count;i++)w->fds[w->fd_count++]=fds[i];
    bytes(w->pending+w->length,data,size);w->length+=(unsigned)size;
    while(w->length>=8) {
        unsigned n=u32(w->pending+4)>>16;
        if(n<8||n%4||n>ORUX_WL_WIRE) {w->failed=true;return false;}
        if(n>w->length) break;
        if(!message(w,w->pending,n,emit,frame,ctx)) {
            struct orux_wl_object *bad=find(w,u32(w->pending));
            w->error_object=u32(w->pending);w->error_type=bad?bad->type:0;
            w->error_opcode=u32(w->pending+4)&65535;w->error_size=n;
            w->failed=true;return false;
        }
        w->length-=n;bytes(w->pending,w->pending+n,w->length);
    }
    return true;
}

bool orux_wl_feed(struct orux_wl *w,const uint8_t *data,size_t size,
                  const uint8_t *fd,size_t fd_size,orux_wl_emit emit,orux_wl_frame frame,void *ctx) {
    struct orux_wl_fd one={fd,fd_size};
    return orux_wl_feed_fds(w,data,size,fd?&one:0,fd?1:0,emit,frame,ctx);
}
