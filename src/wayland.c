/* SPDX-License-Identifier: GPL-2.0-only */
#include "wayland.h"
enum { DISPLAY=1,REGISTRY,COMPOSITOR,SURFACE,REGION,SHM,POOL,BUFFER,CALLBACK,XDG_BASE,XDG_SURFACE,TOPLEVEL,OUTPUT,LAYER_SHELL,LAYER_SURFACE,SEAT,POINTER,KEYBOARD,XDG_POSITIONER,XDG_POPUP,SUBCOMPOSITOR,SUBSURFACE,DECORATION_MANAGER,DECORATION,DATA_MANAGER,DATA_SOURCE,DATA_DEVICE,DATA_OFFER,FOREIGN_MANAGER,FOREIGN_HANDLE,VIEWPORTER,VIEWPORT };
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
static struct orux_wl_object *create_server(struct orux_wl *w,unsigned type){
    if(w->next_server_id<0xff000000u)w->next_server_id=0xff000000u;
    if(w->next_server_id==0xffffffffu)return NULL;
    for(unsigned i=1;i<ORUX_WL_OBJECTS;i++)if(!w->objects[i].id){
        struct orux_wl_object *o=&w->objects[i];clear(o,sizeof(*o));
        o->id=w->next_server_id++;o->type=(uint8_t)type;o->version=1;return o;
    }
    return NULL;
}
void orux_wl_init(struct orux_wl *w) {
    clear(w,sizeof(*w)); w->objects[0].id=1; w->objects[0].type=DISPLAY;
}
/* Keep the last actual client pixels for a viewport-only commit, including
   clients that acquire a viewport after their first buffer. Storage is
   bounded per connection and independent of wl_buffer lifetime. */
void orux_wl_viewport_enable(struct orux_wl *w,void *(*allocate)(size_t),void (*release)(void *,size_t)){
    if(allocate&&release){w->snapshot_allocate=allocate;w->snapshot_release=release;}
}
static void surface_snapshot_drop(struct orux_wl *w,struct orux_wl_object *s){
    if(!s->pixels)return;
    if(w->snapshot_release){w->snapshot_release((void *)s->pixels,s->capacity);w->snapshot_bytes-=s->capacity;}
    s->pixels=NULL;s->capacity=0;s->width=s->height=s->stride=s->format=0;
}
static void queued_snapshot_drop(struct orux_wl *w,struct orux_wl_object *s){
    struct orux_wl_snapshot *q=&s->sub_snapshot;
    if(q->pixels&&w->snapshot_release){w->snapshot_release((void *)q->pixels,q->capacity);w->snapshot_bytes-=q->capacity;}
    *q=(struct orux_wl_snapshot){0};
}
static bool queued_snapshot(struct orux_wl *w,struct orux_wl_object *s,const struct orux_wl_object *b){
    struct orux_wl_snapshot *q=&s->sub_snapshot;
    if(!b){queued_snapshot_drop(w,s);return true;}
    size_t stride=(size_t)b->width*4u,needed=stride*b->height;
    if(!needed||needed>64u*1024u*1024u||w->snapshot_bytes-q->capacity>64u*1024u*1024u-needed)return false;
    if(q->capacity!=needed){
        uint8_t *next=w->snapshot_allocate(needed);if(!next)return false;
        queued_snapshot_drop(w,s);q->pixels=next;q->capacity=needed;w->snapshot_bytes+=needed;
    }
    if(stride==b->stride)__builtin_memcpy((void *)q->pixels,b->pixels,needed);
    else for(unsigned y=0;y<b->height;y++)__builtin_memcpy((uint8_t *)q->pixels+y*stride,b->pixels+(size_t)y*b->stride,stride);
    q->width=b->width;q->height=b->height;q->stride=(uint32_t)stride;q->format=b->format;return true;
}
static void queued_snapshot_apply(struct orux_wl *w,struct orux_wl_object *s){
    surface_snapshot_drop(w,s);
    struct orux_wl_snapshot *q=&s->sub_snapshot;
    s->pixels=q->pixels;s->capacity=q->capacity;s->width=q->width;s->height=q->height;
    s->stride=q->stride;s->format=q->format;*q=(struct orux_wl_snapshot){0};
}
void orux_wl_release_surfaces(struct orux_wl *w){
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==SURFACE){
        surface_snapshot_drop(w,&w->objects[i]);queued_snapshot_drop(w,&w->objects[i]);
    }
}
static bool surface_snapshot(struct orux_wl *w,struct orux_wl_object *s,const struct orux_wl_object *b){
    if(!w->snapshot_allocate)return true;
    if(!b){surface_snapshot_drop(w,s);return true;}
    size_t stride=(size_t)b->width*4u,needed=stride*b->height;
    if(!needed||needed>64u*1024u*1024u||w->snapshot_bytes-s->capacity>64u*1024u*1024u-needed)return false;
    if(s->capacity!=needed){
        uint8_t *next=w->snapshot_allocate(needed);if(!next)return false;
        surface_snapshot_drop(w,s);s->pixels=next;s->capacity=needed;w->snapshot_bytes+=needed;
    }
    if(stride==b->stride)__builtin_memcpy((void *)s->pixels,b->pixels,needed);
    else for(unsigned y=0;y<b->height;y++)__builtin_memcpy((uint8_t *)s->pixels+y*stride,b->pixels+(size_t)y*b->stride,stride);
    s->width=b->width;s->height=b->height;s->stride=(uint32_t)stride;s->format=b->format;return true;
}
static bool viewport_error(orux_wl_emit,void *,uint32_t,unsigned,const char *);
static bool viewport_resolve(const struct orux_vp_state *state,unsigned width,unsigned height,unsigned scale,
                             struct orux_vp_geometry *geo,orux_wl_emit emit,void *ctx,uint32_t object){
    if(!width||!height||(!state->source_set&&!state->dest_set))return true;
    enum orux_vp_result status=orux_vp_resolve(state,width,height,scale?scale:1,geo);
    if(status==ORUX_VP_OK)return true;
    if(!object)return false;
    if(status==ORUX_VP_BAD_SIZE)return viewport_error(emit,ctx,object,1,"non-integral viewport size");
    if(status==ORUX_VP_OUT_OF_BUFFER)return viewport_error(emit,ctx,object,2,"source outside buffer");
    return viewport_error(emit,ctx,object,0,"invalid viewport value");
}
static bool surface_viewport(struct orux_wl_object *s,const struct orux_wl_object *b,orux_wl_emit emit,void *ctx){
    return !b||!b->pixels||viewport_resolve(&s->vp_current,b->width,b->height,s->scale,&s->vp_geometry,emit,ctx,s->viewport_id);
}
/* Standalone wire consumers may use a void callback; the production UI
   explicitly reports whether the actual backing cache accepted a frame. */
void orux_wl_require_frame_result(struct orux_wl *w,bool required){w->frame_result_required=required;}
void orux_wl_report_frame_result(struct orux_wl *w,bool accepted){w->frame_result=accepted;}
static void frame_begin(struct orux_wl *w){w->frame_result=!w->frame_result_required;}
static void frame_crop(struct orux_wl *w,const struct orux_wl_object *s){
    w->frame_cropped=s->vp_current.source_set||s->vp_current.dest_set;
    if(w->frame_cropped)w->frame_viewport=s->vp_geometry;
}
static void viewport_display(struct orux_wl_object *s,unsigned width,unsigned height,unsigned clip_x,unsigned clip_y){
    s->vp_display_width=width;s->vp_display_height=height;s->vp_clip_x=clip_x;s->vp_clip_y=clip_y;
}
static uint32_t viewport_coordinate(int at,unsigned clip,unsigned logical,unsigned display){
    int64_t pos=(int64_t)at+clip;
    uint64_t magnitude=(uint64_t)(pos<0?-pos:pos)*logical;
    unsigned d=display?display:1;
    uint64_t whole=magnitude/d;
    uint64_t value=whole>8388608u?UINT64_C(0x80000000):whole*256+(magnitude%d)*256/d;
    uint64_t limit=pos<0?UINT64_C(0x80000000):INT32_MAX;
    if(value>limit)value=limit;
    return pos<0?0u-(uint32_t)value:(uint32_t)value;
}
static void frame_clip(struct orux_wl *w,unsigned left,unsigned top,unsigned right,unsigned bottom,unsigned width,unsigned height){
    struct orux_vp_geometry *g=&w->frame_viewport;
    uint32_t x0=(uint32_t)((uint64_t)g->width*left/width),x1=(uint32_t)((uint64_t)g->width*right/width);
    uint32_t y0=(uint32_t)((uint64_t)g->height*top/height),y1=(uint32_t)((uint64_t)g->height*bottom/height);
    if(x1==x0)x1=x0+1;
    if(y1==y0)y1=y0+1;
    g->x+=x0;g->y+=y0;g->width=x1-x0;g->height=y1-y0;
}
/* The kernel calls this only after the real shared file has grown in-place.
   The protocol pool still changes size only on a valid resize request. */
void orux_wl_grow_shm(struct orux_wl *w,const uint8_t *base,size_t size){
    if(!base)return;
    for(unsigned i=0;i<w->fd_count;i++)if(w->fds[i].pixels==base&&w->fds[i].size<size)w->fds[i].size=size;
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
        struct orux_wl_object *o=&w->objects[i];
        if(o->id&&o->type==POOL&&o->pixels==base&&o->backing_capacity<size)o->backing_capacity=size;
    }
}
void orux_wl_window_actions(struct orux_wl *w,orux_wl_window_action action){w->window_action=action;}
void orux_wl_external_focus(struct orux_wl *w,bool enabled){w->external_focus=enabled;}
void orux_wl_set_frame_time(struct orux_wl *w,uint32_t monotonic_ms){w->frame_time_ms=monotonic_ms;}
static bool event(orux_wl_emit emit,void *ctx,uint32_t id,unsigned op,const uint8_t *args,unsigned size) {
    uint8_t out[128];
    if(size>sizeof(out)-8||size%4) return false;
    put(out,id); put(out+4,((size+8)<<16)|op); if(size) bytes(out+8,args,size);
    return emit(ctx,out,size+8);
}
static bool viewport_error(orux_wl_emit emit,void *ctx,uint32_t id,unsigned code,const char *message){
    uint8_t args[112]={0};unsigned n=(unsigned)len(message)+1,pad=(n+3)&~3u;
    if(pad<=sizeof(args)-12){put(args,id);put(args+4,code);put(args+8,n);bytes(args+12,(const uint8_t *)message,n);
        (void)event(emit,ctx,1,0,args,12+pad);}
    return false; /* wl_display.error is fatal to this connection */
}
static bool value(orux_wl_emit emit,void *ctx,uint32_t id,unsigned op,uint32_t v) {
    uint8_t p[4]; put(p,v); return event(emit,ctx,id,op,p,4);
}
static bool destroy(struct orux_wl_object *obj,orux_wl_emit emit,void *ctx) {
    uint32_t id=obj->id; clear(obj,sizeof(*obj)); return id>=0xff000000u||value(emit,ctx,1,1,id);
}
/* wl_callback.done for frame requests carries milliseconds, not a
   protocol serial. Callback objects form an ordered, bounded list on
   their surface; all committed callbacks complete at the presentation. */
static bool frame_callback_list(struct orux_wl *w,struct orux_wl_object *surface,uint32_t *head,
                                bool presented,orux_wl_emit emit,void *ctx){
    while(*head){
        struct orux_wl_object *cb=find(w,*head);
        if(!cb||cb->type!=CALLBACK||cb->parent!=surface->id)return false;
        *head=cb->attached;
        if(presented&&!value(emit,ctx,cb->id,0,w->frame_time_ms))return false;
        if(!destroy(cb,emit,ctx))return false;
    }
    return true;
}
static bool frame_callbacks(struct orux_wl *w,struct orux_wl_object *surface,bool presented,
                            orux_wl_emit emit,void *ctx){
    if(!frame_callback_list(w,surface,&surface->frame_committed,presented,emit,ctx))return false;
    return presented||frame_callback_list(w,surface,&surface->callback,false,emit,ctx);
}
/* Synchronized subsurfaces can have one committed batch and a second
   uncommitted batch. Parent commit must not complete the latter early. */
static bool frame_commit_callbacks(struct orux_wl *w,struct orux_wl_object *surface){
    if(!surface->callback)return true;
    uint32_t *tail=&surface->frame_committed;
    while(*tail){
        struct orux_wl_object *prior=find(w,*tail);
        if(!prior||prior->type!=CALLBACK||prior->parent!=surface->id)return false;
        tail=&prior->attached;
    }
    *tail=surface->callback;surface->callback=0;
    return true;
}
static bool frame_request(struct orux_wl *w,struct orux_wl_object *surface,uint32_t id){
    struct orux_wl_object *cb=create(w,id,CALLBACK);
    if(!cb)return false;
    cb->parent=surface->id;
    uint32_t *tail=&surface->callback;
    while(*tail){
        struct orux_wl_object *prior=find(w,*tail);
        if(!prior||prior->type!=CALLBACK||prior->parent!=surface->id)return false;
        tail=&prior->attached;
    }
    *tail=id;
    return true;
}
/* Clipboard-only Wayland data-device v1. Data stays inside the guest:
   no host clipboard, no invented MIME types, no direct file reads. */
static bool wl_string(const uint8_t *a,unsigned argc,bool nullable,const char **out){
    if(argc<4)return false;
    unsigned sl=u32(a);
    if(!sl){*out=NULL;return nullable&&argc==4;}
    if(sl>argc-4||argc!=4+((sl+3)&~3u)||a[4+sl-1])return false;
    for(unsigned i=0;i+1<sl;i++)if(!a[4+i])return false;
    *out=(const char *)a+4;return true;
}
static bool string_event(orux_wl_emit emit,void *ctx,uint32_t id,unsigned op,const char *str){
    uint8_t a[ORUX_WL_MIME_BYTES+4]={0};unsigned n=(unsigned)len(str)+1,pad=(n+3)&~3u;
    if(n>ORUX_WL_MIME_BYTES)return false;
    put(a,n);bytes(a+4,(const uint8_t *)str,n);return event(emit,ctx,id,op,a,4+pad);
}
void orux_wl_clipboard_enable(struct orux_wl *w,orux_wl_clip_set set,orux_wl_clip_receive receive,
                              orux_wl_clip_sync sync,orux_wl_pipe_hold hold,orux_wl_pipe_release release){
    w->clip_set=set;w->clip_receive=receive;w->clip_sync=sync;w->pipe_hold=hold;w->pipe_release=release;
}
static struct orux_wl_clip_source *clip_source(struct orux_wl *w,uint32_t id){
    if(!id)return NULL;
    for(unsigned i=0;i<ORUX_WL_CLIP_SOURCES;i++)if(w->clip_sources[i].id==id)return &w->clip_sources[i];
    return NULL;
}
const struct orux_wl_clip_source *orux_wl_clipboard_source(const struct orux_wl *w,uint32_t id){
    if(!id)return NULL;
    for(unsigned i=0;i<ORUX_WL_CLIP_SOURCES;i++)if(w->clip_sources[i].id==id)return &w->clip_sources[i];
    return NULL;
}
bool orux_wl_clipboard_has_mime(const struct orux_wl_clip_source *s,const char *mime){
    if(!s||!mime)return false;
    size_t n=len(mime);if(n>=ORUX_WL_MIME_BYTES)return false;
    for(unsigned i=0;i<s->count;i++){
        if(len(s->mime[i])!=n)continue;
        unsigned j=0;while(j<n&&s->mime[i][j]==mime[j])j++;
        if(j==n)return true;
    }
    return false;
}
bool orux_wl_clipboard_selection(struct orux_wl *w,bool focused,uint64_t token,const struct orux_wl_clip_source *source,
                                orux_wl_emit emit,void *ctx){
    if(!w->clip_set)return true;
    /* Wayland selection is announced on keyboard focus or a real
       selection change. In particular, never send selection(nil) during
       an unfocused client's initial registry/device roundtrip: Qt has
       not yet initialized its clipboard object. On focus loss discard
       our delivery bookkeeping; stale offers cannot transfer data. */
    if(!source||!source->count)token=0;
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
        struct orux_wl_object *device=&w->objects[i];
        if(!device->id||device->type!=DATA_DEVICE)continue;
        if(!focused||!w->focused){
            device->clip_sent=false;device->clip_token=0;
            for(unsigned j=0;j<ORUX_WL_OBJECTS;j++)if(w->objects[j].id&&w->objects[j].type==DATA_OFFER&&w->objects[j].parent==device->id)
                w->objects[j].clip_sent=false;
            continue;
        }
        if(device->clip_sent&&device->clip_token==token)continue;
        for(unsigned j=0;j<ORUX_WL_OBJECTS;j++)if(w->objects[j].id&&w->objects[j].type==DATA_OFFER&&w->objects[j].parent==device->id)
            w->objects[j].clip_sent=false;
        uint32_t offer_id=0;
        if(token){
            struct orux_wl_object *offer=create_server(w,DATA_OFFER);
            if(!offer)return false;
            offer->clip_token=token;offer->parent=device->id;offer->clip_sent=true;offer_id=offer->id;
            if(!value(emit,ctx,device->id,0,offer_id))return false;
            for(unsigned j=0;j<source->count;j++)if(!string_event(emit,ctx,offer_id,0,source->mime[j]))return false;
        }
        if(!value(emit,ctx,device->id,5,offer_id))return false;
        device->clip_sent=true;device->clip_token=token;
    }
    return true;
}
bool orux_wl_clipboard_send(struct orux_wl *w,uint32_t id,const char *mime,orux_wl_emit emit,void *ctx){
    return orux_wl_clipboard_has_mime(orux_wl_clipboard_source(w,id),mime)&&string_event(emit,ctx,id,1,mime);
}
bool orux_wl_clipboard_cancel(struct orux_wl *w,uint32_t id,orux_wl_emit emit,void *ctx){
    return !orux_wl_clipboard_source(w,id)||event(emit,ctx,id,2,0,0);
}
static void input_serial(struct orux_wl *w,uint32_t serial){
    w->input_serials[w->input_serial_next++%8]=serial;
}
bool orux_wl_clipboard_serial(const struct orux_wl *w,uint32_t serial){
    if(!serial||!w->focused)return false;
    for(unsigned i=0;i<8;i++)if(w->input_serials[i]==serial)return true;
    return false;
}
static void pop_fd(struct orux_wl *w,void *ctx){
    if(!w->fd_count)return;
    if(w->fds[0].pipe&&w->pipe_release)w->pipe_release(ctx,w->fds[0].pipe);
    for(unsigned i=1;i<w->fd_count;i++)w->fds[i-1]=w->fds[i];
    --w->fd_count;w->fds[w->fd_count]=(struct orux_wl_fd){0};
}
void orux_wl_release_pending_fds(struct orux_wl *w,void *ctx){while(w->fd_count)pop_fd(w,ctx);}

/* wlr foreign toplevel v1, bound only by a trusted desktop panel.
   Handles describe real compositor windows, not process names or fake frames. */
void orux_wl_foreign_enable(struct orux_wl *w,orux_wl_foreign_action action){w->foreign_action=action;}
static const struct orux_wl_foreign_window *foreign_find(const struct orux_wl_foreign_window *list,unsigned count,uint64_t token){
    for(unsigned i=0;i<count;i++)if(list[i].token==token)return &list[i];
    return NULL;
}
static bool string_same(const char *a,const char *b){
    size_t n=len(a);if(n!=len(b))return false;
    for(size_t i=0;i<n;i++)if(a[i]!=b[i])return false;
    return true;
}
static bool foreign_update(struct orux_wl *w,struct orux_wl_object *h,
                           const struct orux_wl_foreign_window *info,orux_wl_emit emit,void *ctx){
    if(h->foreign_closed)return true;
    if(!info){if(!event(emit,ctx,h->id,6,NULL,0))return false;h->foreign_closed=true;return true;}
    bool changed=false;unsigned output=0;
    if(info->visible)for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==OUTPUT){output=w->objects[i].id;break;}
    if(!h->foreign_sent||!string_same(h->title,info->title)){
        if(!string_event(emit,ctx,h->id,0,info->title))return false;
        clear(h->title,sizeof(h->title));bytes((uint8_t*)h->title,(const uint8_t*)info->title,len(info->title)+1);changed=true;
    }
    if(!h->foreign_sent||!string_same(h->app_id,info->app_id)){
        if(!string_event(emit,ctx,h->id,1,info->app_id))return false;
        clear(h->app_id,sizeof(h->app_id));bytes((uint8_t*)h->app_id,(const uint8_t*)info->app_id,len(info->app_id)+1);changed=true;
    }
    if(h->foreign_output!=output){
        if(h->foreign_output&&!value(emit,ctx,h->id,3,h->foreign_output))return false;
        if(output&&!value(emit,ctx,h->id,2,output))return false;
        h->foreign_output=output;changed=true;
    }
    if(!h->foreign_sent||h->foreign_state!=info->state){
        uint8_t a[16]={0};unsigned n=0;
        if(info->state&ORUX_FOREIGN_MAX){put(a+4+n,0);n+=4;}
        if(info->state&ORUX_FOREIGN_MIN){put(a+4+n,1);n+=4;}
        if(info->state&ORUX_FOREIGN_ACTIVE){put(a+4+n,2);n+=4;}
        put(a,n);if(!event(emit,ctx,h->id,4,a,4+n))return false;
        h->foreign_state=info->state;changed=true;
    }
    h->foreign_sent=true;
    return !changed||event(emit,ctx,h->id,5,NULL,0);
}
bool orux_wl_foreign_sync(struct orux_wl *w,const struct orux_wl_foreign_window *list,unsigned count,orux_wl_emit emit,void *ctx){
    if(!w->foreign_action)return true;
    if(count>ORUX_FOREIGN_WINDOWS||(!list&&count))return false;
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
        struct orux_wl_object *h=&w->objects[i];
        if(h->id&&h->type==FOREIGN_HANDLE&&!foreign_update(w,h,foreign_find(list,count,h->foreign_token),emit,ctx))return false;
    }
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
        struct orux_wl_object *m=&w->objects[i];if(!m->id||m->type!=FOREIGN_MANAGER)continue;
        for(unsigned k=0;k<ORUX_FOREIGN_WINDOWS;k++)
            if(m->foreign_ignored[k]&&!foreign_find(list,count,m->foreign_ignored[k]))m->foreign_ignored[k]=0;
        for(unsigned j=0;j<count;j++){
            bool exists=false;
            for(unsigned k=0;k<ORUX_FOREIGN_WINDOWS;k++)if(m->foreign_ignored[k]==list[j].token)exists=true;
            for(unsigned k=0;k<ORUX_WL_OBJECTS;k++){
                struct orux_wl_object *h=&w->objects[k];
                if(h->id&&h->type==FOREIGN_HANDLE&&h->foreign_epoch==m->foreign_epoch&&h->foreign_token==list[j].token)exists=true;
            }
            if(exists)continue;
            struct orux_wl_object *h=create_server(w,FOREIGN_HANDLE);if(!h)return false;
            h->foreign_epoch=m->foreign_epoch;h->foreign_token=list[j].token;
            if(!value(emit,ctx,m->id,0,h->id)||!foreign_update(w,h,&list[j],emit,ctx))return false;
        }
    }
    return true;
}
/* Core Wayland XML and wlr-layer-shell-unstable-v1.xml, versioned to implemented requests. */
static const char *const globals[]={"wl_compositor","wl_shm","xdg_wm_base","wl_output","zwlr_layer_shell_v1","wl_seat","wl_subcompositor","zxdg_decoration_manager_v1","wl_data_device_manager","zwlr_foreign_toplevel_manager_v1","wp_viewporter"};
static const unsigned types[]={COMPOSITOR,SHM,XDG_BASE,OUTPUT,LAYER_SHELL,SEAT,SUBCOMPOSITOR,DECORATION_MANAGER,DATA_MANAGER,FOREIGN_MANAGER,VIEWPORTER};
static const unsigned versions[]={4,1,1,2,4,4,1,1,1,1,1};
static bool output_info(struct orux_wl_object *o,orux_wl_emit emit,void *ctx) {
    uint8_t g[48]={0},mode[16]={0};
    put(g+8,280);put(g+12,210);put(g+20,8);bytes(g+24,(const uint8_t *)"BasicOS",8);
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

/* xdg-decoration v1: a real negotiated server frame is opt-in.
   Mode takes effect only when the matching configure is acked and committed. */
static bool configure_toplevel(struct orux_wl *w,struct orux_wl_object *xdg,
                                struct orux_wl_object *top,orux_wl_emit emit,void *ctx){
    uint8_t cfg[20]={0};put(cfg,800);put(cfg+4,600);
    bool activated=orux_wl_toplevel_root(w,w->focused)==xdg->attached;
    unsigned states=0;
    if(top->window_maximized){put(cfg+12+states,1);states+=4;}
    if(activated){put(cfg+12+states,4);states+=4;}
    put(cfg+8,states);
    bool decoration_changed=top->decoration_id&&top->decoration_requested!=top->decoration_sent;
    uint32_t serial=++w->serial;
    if(decoration_changed&&!value(emit,ctx,top->decoration_id,0,top->decoration_requested))return false;
    if(!event(emit,ctx,top->id,0,cfg,12+states)||!value(emit,ctx,xdg->id,0,serial))return false;
    if(decoration_changed){top->decoration_sent=top->decoration_requested;top->decoration_serial=serial;}
    return true;
}

/* xdg-shell v1 positioning: anchor and gravity are directional enums,
   with flip, then slide, then resize constraints on each output axis. */
static int edge_axis(unsigned e,bool horizontal){
    if(horizontal){if(e==3||e==5||e==6)return -1;if(e==4||e==7||e==8)return 1;}
    else{if(e==1||e==5||e==7)return -1;if(e==2||e==6||e==8)return 1;}
    return 0;
}
static int64_t position_value(int origin,int extent,unsigned size,int anchor,int gravity,int offset){
    int64_t point=(int64_t)origin+(anchor<0?0:anchor>0?extent:extent/2);
    return point+(gravity<0?-(int64_t)size:gravity>0?0:-(int64_t)size/2)+offset;
}
static bool fit_axis(int64_t pos,unsigned size,unsigned limit){
    return pos>=0&&pos+(int64_t)size<=limit;
}
static bool popup_axis(int origin,int extent,unsigned limit,unsigned flags,int anchor,int gravity,int offset,
                       unsigned *size,int32_t *result){
    int64_t pos=position_value(origin,extent,*size,anchor,gravity,offset);
    if(!fit_axis(pos,*size,limit)&&(flags&4)){
        int64_t flipped=position_value(origin,extent,*size,-anchor,-gravity,offset);
        if(fit_axis(flipped,*size,limit))pos=flipped;
    }
    if(!fit_axis(pos,*size,limit)&&(flags&1)&&*size<=limit){
        if(pos<0)pos=0;else if(pos+(int64_t)*size>limit)pos=limit-*size;
    }
    if(!fit_axis(pos,*size,limit)&&(flags&16)){
        int64_t end=pos+*size;
        if(pos<0)pos=0;
        if(end>limit)end=limit;
        if(end<=pos)return false;
        *size=(unsigned)(end-pos);
    }
    if(pos<INT32_MIN||pos>INT32_MAX)return false;
    *result=(int32_t)pos;return true;
}
static void layer_geometry(struct orux_wl_object *role,unsigned *x,unsigned *y,unsigned *width,unsigned *height){
    *width=bound(role->width,800);*height=bound(role->height,600);
    int posx=(role->anchor&4)?role->margins[3]:(role->anchor&8)?(int)(800-*width)-role->margins[1]:(int)(800-*width)/2;
    int posy=(role->anchor&1)?role->margins[0]:(role->anchor&2)?(int)(600-*height)-role->margins[2]:(int)(600-*height)/2;
    *x=placement(posx,800-*width);*y=placement(posy,600-*height);
}
static bool popup_parent_geometry(struct orux_wl *w,unsigned id,int *x,int *y){
    struct orux_wl_object *surface=find(w,id);
    struct orux_wl_object *role=surface&&surface->type==SURFACE?find(w,surface->parent):NULL;
    if(!role||!surface->configured)return false;
    if(role->type==LAYER_SURFACE){
        unsigned px,py,pw,ph;layer_geometry(role,&px,&py,&pw,&ph);
        *x=(int)px;*y=(int)py;return true;
    }
    if(role->type==XDG_SURFACE){
        struct orux_wl_object *top=find(w,role->parent);
        if(!top)return false;
        if(top->type==TOPLEVEL){*x=role->geometry_x;*y=role->geometry_y;return true;}
        if(top->type==XDG_POPUP&&top->mapped){*x=top->popup_x+role->geometry_x;*y=top->popup_y+role->geometry_y;return true;}
    }
    return false;
}
static bool popup_configure(struct orux_wl *w,struct orux_wl_object *xdg,struct orux_wl_object *popup,
                            orux_wl_emit emit,void *ctx){
    int x,y;if(!popup_parent_geometry(w,popup->popup_parent,&x,&y))return false;
    struct orux_wl_position *p=&popup->position;
    if(!popup_axis(x+p->ax,p->aw,800,p->constraint,edge_axis(p->anchor,true),edge_axis(p->gravity,true),p->ox,
                   &popup->width,&popup->popup_x)||
       !popup_axis(y+p->ay,p->ah,600,p->constraint>>1,edge_axis(p->anchor,false),edge_axis(p->gravity,false),p->oy,
                   &popup->height,&popup->popup_y))return false;
    uint8_t cfg[16];put(cfg,(uint32_t)(popup->popup_x-x));put(cfg+4,(uint32_t)(popup->popup_y-y));
    put(cfg+8,popup->width);put(cfg+12,popup->height);
    return event(emit,ctx,popup->id,0,cfg,16)&&value(emit,ctx,xdg->id,0,++w->serial);
}
static void popup_hide(struct orux_wl *w,struct orux_wl_object *popup,orux_wl_frame frame,void *ctx){
    struct orux_wl_object *xdg=find(w,popup->parent);
    if(popup->mapped&&xdg&&frame){w->frame_surface=xdg->attached;w->frame_layer=3;
        frame(ctx,NULL,0,0,0,0,0,0,0,true,false);}
    popup->mapped=false;
}
static bool registry(struct orux_wl *w,orux_wl_emit emit,void *ctx,uint32_t id) {
    for(unsigned i=0;i<sizeof(types)/sizeof(*types);i++) {
        if(types[i]==SEAT&&!w->keymap_fd)continue;
        if(types[i]==DATA_MANAGER&&!w->clip_set)continue;
        if(types[i]==FOREIGN_MANAGER&&!w->foreign_action)continue;
        if(types[i]==VIEWPORTER&&!w->snapshot_allocate)continue;
        uint8_t p[64]={0}; size_t n=len(globals[i])+1; unsigned padded=(unsigned)(n+3)&~3u;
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
    uint8_t p[112]={0};unsigned n=0;put(p,++w->serial);input_serial(w,w->serial);put(p+4,w->focused);
    for(unsigned i=1;i<256&&n<24;i++)if(w->keys[i]){put(p+12+n*4,i);++n;}
    put(p+8,n*4);
    return event(emit,ctx,k->id,1,p,12+n*4)&&keyboard_mods(w,k,emit,ctx);
}
bool orux_wl_focus(struct orux_wl *w,uint32_t surface,orux_wl_emit emit,void *ctx){
    struct orux_wl_object *target=find(w,surface),*previous=find(w,w->focused);
    if(!target||target->type!=SURFACE)surface=0;
    if(!previous||previous->type!=SURFACE)w->focused=0;
    if(w->focused==surface)return true;
    uint32_t old=w->focused,old_root=orux_wl_toplevel_root(w,old);
    clear(w->input_serials,sizeof(w->input_serials));
    w->focused=surface;
    uint32_t new_root=orux_wl_toplevel_root(w,surface);
    if(old)for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==KEYBOARD){
        uint8_t p[8];put(p,++w->serial);put(p+4,old);
        if(!event(emit,ctx,w->objects[i].id,2,p,8))return false;
    }
    if(w->clip_sync)w->clip_sync(ctx); /* selection precedes keyboard enter */
    if(surface)for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==KEYBOARD)
        if(!keyboard_enter(w,&w->objects[i],emit,ctx))return false;
    if(old_root!=new_root){
        uint32_t roots[2]={old_root,new_root};
        for(unsigned i=0;i<2;i++){
            struct orux_wl_object *s=find(w,roots[i]);
            struct orux_wl_object *xdg=s&&s->mapped?find(w,s->parent):NULL;
            struct orux_wl_object *top=xdg&&xdg->type==XDG_SURFACE?find(w,xdg->parent):NULL;
            if(top&&top->type==TOPLEVEL&&!configure_toplevel(w,xdg,top,emit,ctx))return false;
        }
    }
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
        uint8_t p[16];put(p,++w->serial);input_serial(w,w->serial);put(p+4,time);put(p+8,key);put(p+12,down?1u:0u);
        if(!event(emit,ctx,w->objects[i].id,3,p,16))return false;
        if((prior!=modifiers(w)||locked!=w->locked_mods)&&!keyboard_mods(w,&w->objects[i],emit,ctx))return false;
    }
    return true;
}
bool orux_wl_layer_keyboard(struct orux_wl *w,uint32_t surface){
    struct orux_wl_object *s=find(w,surface),*role=s&&s->parent?find(w,s->parent):NULL;
    return role&&role->type==LAYER_SURFACE&&role->keyboard_interactivity!=0;
}
/* Resolve a subsurface or popup to its actual containing toplevel.
   Layer-shell popups deliberately have no ordinary toplevel root. */
uint32_t orux_wl_toplevel_root(struct orux_wl *w,uint32_t surface){
    for(unsigned i=0;i<ORUX_WL_OBJECTS&&surface;i++){
        struct orux_wl_object *s=find(w,surface),*role=s&&s->type==SURFACE?find(w,s->parent):NULL;
        if(!role)return 0;
        if(role->type==SUBSURFACE){surface=role->parent;continue;}
        if(role->type!=XDG_SURFACE)return 0;
        struct orux_wl_object *child=find(w,role->parent);
        if(!child)return 0;
        if(child->type==TOPLEVEL)return surface;
        if(child->type==XDG_POPUP){surface=child->popup_parent;continue;}
        return 0;
    }
    return 0;
}
static struct orux_wl_object *toplevel_for_surface(struct orux_wl *w,uint32_t surface,
                                                 struct orux_wl_object **xdg){
    struct orux_wl_object *s=find(w,surface);
    *xdg=s&&s->type==SURFACE?find(w,s->parent):NULL;
    struct orux_wl_object *top=*xdg&&(*xdg)->type==XDG_SURFACE?find(w,(*xdg)->parent):NULL;
    return top&&top->type==TOPLEVEL?top:NULL;
}
bool orux_wl_toplevel_info(struct orux_wl *w,uint32_t surface,const char **title,const char **app_id){
    struct orux_wl_object *xdg,*top=toplevel_for_surface(w,surface,&xdg);
    if(!top)return false;
    *title=top->title;*app_id=top->app_id;return true;
}
unsigned orux_wl_toplevel_state(struct orux_wl *w,uint32_t surface){
    struct orux_wl_object *xdg,*top=toplevel_for_surface(w,surface,&xdg);
    return top?((top->window_maximized?ORUX_WL_MAXIMIZED:0)|(top->window_minimized?ORUX_WL_MINIMIZED:0)):0;
}
bool orux_wl_toplevel_change(struct orux_wl *w,uint32_t surface,unsigned action,orux_wl_emit emit,void *ctx){
    struct orux_wl_object *xdg,*top=toplevel_for_surface(w,surface,&xdg);
    if(!top)return false;
    if(action==ORUX_WL_MINIMIZE||action==ORUX_WL_RESTORE){top->window_minimized=action==ORUX_WL_MINIMIZE;return true;}
    if(action!=ORUX_WL_MAXIMIZE&&action!=ORUX_WL_UNMAXIMIZE)return false;
    bool value=action==ORUX_WL_MAXIMIZE;
    if(value==top->window_maximized)return true;
    top->window_maximized=value;
    struct orux_wl_object *s=find(w,surface);
    return !s||!s->configured||configure_toplevel(w,xdg,top,emit,ctx);
}
bool orux_wl_toplevel_close(struct orux_wl *w,uint32_t surface,orux_wl_emit emit,void *ctx){
    struct orux_wl_object *s=find(w,surface),*role=s&&s->parent?find(w,s->parent):NULL;
    struct orux_wl_object *top=role&&role->type==XDG_SURFACE?find(w,role->parent):NULL;
    return top&&top->type==TOPLEVEL&&event(emit,ctx,top->id,1,0,0);
}
/* Native SHM subsurfaces occupy the parent toplevel's coordinate space.
   Keep a committed buffer until replaced, so repositioning never reads a
   released client buffer. Synchronized commits latch at the parent commit. */
static void subsurface_hide(struct orux_wl *w,struct orux_wl_object *role,orux_wl_frame frame,void *ctx){
    if(role->mapped&&frame){w->frame_surface=role->attached;w->frame_layer=role->sub_below?4:5;
        frame(ctx,NULL,0,0,0,0,0,0,0,true,false);}
    role->mapped=false;
}
static bool subsurface_release(struct orux_wl *w,struct orux_wl_object *role,orux_wl_emit emit,void *ctx){
    struct orux_wl_object *b=find(w,role->sub_buffer);
    role->sub_buffer=0;role->pixels=NULL;role->capacity=0;
    return !b||b->type!=BUFFER||event(emit,ctx,b->id,0,0,0);
}
static bool subsurface_origin(struct orux_wl *w,struct orux_wl_object *role,int64_t *x,int64_t *y){
    *x=*y=0;
    for(unsigned n=0;n<ORUX_WL_OBJECTS&&role&&role->type==SUBSURFACE;n++){
        *x+=role->sub_x;*y+=role->sub_y;
        struct orux_wl_object *parent=find(w,role->parent);
        if(!parent||parent->type!=SURFACE)return false;
        role=find(w,parent->parent);
        if(!role||role->type!=SUBSURFACE)return parent->mapped;
        if(!role->mapped)return false;
    }
    return false;
}
static bool subsurface_synced(struct orux_wl *w,struct orux_wl_object *role){
    for(unsigned n=0;n<ORUX_WL_OBJECTS&&role&&role->type==SUBSURFACE;n++){
        if(role->sub_sync)return true;
        struct orux_wl_object *parent=find(w,role->parent);
        role=parent?find(w,parent->parent):NULL;
    }
    return false;
}
static bool subsurface_draw(struct orux_wl *w,struct orux_wl_object *role,orux_wl_emit emit,orux_wl_frame frame,void *ctx){
    int64_t x,y;
    struct orux_wl_object *child=find(w,role->attached);
    if(!child||!role->pixels||!subsurface_origin(w,role,&x,&y)){subsurface_hide(w,role,frame,ctx);return true;}
    unsigned scale=child->scale?child->scale:1;
    bool viewport=child->vp_current.source_set||child->vp_current.dest_set;
    unsigned dw=viewport?child->vp_geometry.logical_width:role->width/scale,dh=viewport?child->vp_geometry.logical_height:role->height/scale;
    int64_t right=x+dw,bottom=y+dh;
    unsigned vx=x<0?0:x>800?800:(unsigned)x,vy=y<0?0:y>600?600:(unsigned)y;
    unsigned ex=right<0?0:right>800?800:(unsigned)right,ey=bottom<0?0:bottom>600?600:(unsigned)bottom;
    if(!dw||!dh||ex<=vx||ey<=vy){subsurface_hide(w,role,frame,ctx);return true;}
    unsigned sx=(unsigned)(vx-x)*scale,sy=(unsigned)(vy-y)*scale;
    w->frame_surface=child->id;w->frame_layer=role->sub_below?4:5;
    frame_crop(w,child);viewport_display(child,dw,dh,(unsigned)(vx-x),(unsigned)(vy-y));
    if(frame){
        frame_begin(w);
        if(viewport){frame_clip(w,(unsigned)(vx-x),(unsigned)(vy-y),(unsigned)(ex-x),(unsigned)(ey-y),dw,dh);
            frame(ctx,role->pixels,role->width,role->height,role->stride,vx,vy,ex-vx,ey-vy,true,role->format==1);}
        else frame(ctx,role->pixels+(size_t)sy*role->stride+sx*4,(ex-vx)*scale,(ey-vy)*scale,
                   role->stride,vx,vy,ex-vx,ey-vy,true,role->format==1);
        if(!w->frame_result){w->frame_cropped=false;return viewport_error(emit,ctx,1,2,"surface backing rejected");}
    }
    w->frame_cropped=false;
    role->mapped=true;return true;
}
/* Parent commit must consume exactly the state committed by the child,
   not a later pending attach. The production compositor owns a bounded
   pixel copy as soon as the child commits, so wl_buffer destruction or
   client reuse before the parent commit cannot change displayed bytes. */
static bool subsurface_stage(struct orux_wl *w,struct orux_wl_object *role,struct orux_wl_object *child,orux_wl_emit emit,void *ctx){
    if(!child->pending_attach)return true;
    struct orux_wl_object *b=find(w,child->attached);
    if(child->attached&&(!b||b->type!=BUFFER))return false;
    if(w->snapshot_allocate){
        if(!queued_snapshot(w,child,b))return viewport_error(emit,ctx,1,2,"viewport snapshot budget exhausted");
        if(b&&!event(emit,ctx,b->id,0,0,0))return false;
        child->sub_cached_buffer=0; /* compositor no longer needs wl_buffer */
    }else{
        struct orux_wl_object *prior=find(w,child->sub_cached_buffer);
        if(child->sub_cached_attach&&prior&&prior->type==BUFFER&&prior->id!=role->sub_buffer&&prior->id!=child->attached&&
           !event(emit,ctx,prior->id,0,0,0))return false;
        child->sub_cached_buffer=child->attached;
    }
    child->sub_cached_attach=true;child->attached=0;child->pending_attach=false;return true;
}
static bool subsurface_apply(struct orux_wl *w,struct orux_wl_object *role,orux_wl_emit emit,orux_wl_frame frame,void *ctx){
    struct orux_wl_object *child=find(w,role->attached);
    if(!child||child->type!=SURFACE)return false;
    if(role->sub_cached&&child->vp_cached_dirty){child->vp_current=child->vp_cached;child->vp_cached_dirty=false;}
    if(role->sub_cached&&child->cached_scale){child->scale=child->cached_scale;child->cached_scale=0;}
    if(role->sub_cached&&child->sub_cached_attach){
        const struct orux_wl_object *content=NULL;
        if(w->snapshot_allocate){
            if(!subsurface_release(w,role,emit,ctx))return false;
            queued_snapshot_apply(w,child);content=child;
        }else{
            struct orux_wl_object *b=find(w,child->sub_cached_buffer);
            if(child->sub_cached_buffer&&(!b||b->type!=BUFFER))return false;
            if(role->sub_buffer!=child->sub_cached_buffer&&!subsurface_release(w,role,emit,ctx))return false;
            content=b;role->sub_buffer=b?b->id:0;
        }
        if(content&&content->pixels){
            role->pixels=content->pixels;role->capacity=content->capacity;
            role->width=content->width;role->height=content->height;role->stride=content->stride;role->format=content->format;
        }
        child->sub_cached_buffer=0;child->sub_cached_attach=false;
    }
    if(role->sub_cached&&role->pixels&&!surface_viewport(child,role,emit,ctx))return false;
    if(!subsurface_draw(w,role,emit,frame,ctx))return false;
    if(role->sub_cached&&!frame_callbacks(w,child,true,emit,ctx))return false;
    role->sub_cached=false;return true;
}
static bool subsurface_children(struct orux_wl *w,uint32_t parent,orux_wl_emit emit,orux_wl_frame frame,void *ctx,unsigned depth){
    if(depth>=ORUX_WL_OBJECTS)return false;
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
        struct orux_wl_object *role=&w->objects[i];
        if(!role->id||role->type!=SUBSURFACE||role->parent!=parent||!role->attached)continue;
        if(role->sub_position_pending){role->sub_x=role->sub_next_x;role->sub_y=role->sub_next_y;role->sub_position_pending=false;}
        if(role->sub_stack_pending){role->sub_below=role->sub_next_below;role->sub_stack_pending=false;}
        if(!subsurface_apply(w,role,emit,frame,ctx)||
           !subsurface_children(w,role->attached,emit,frame,ctx,depth+1))return false;
    }
    return true;
}
static void subsurface_hide_children(struct orux_wl *w,uint32_t parent,orux_wl_frame frame,void *ctx,unsigned depth){
    if(depth>=ORUX_WL_OBJECTS)return;
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
        struct orux_wl_object *role=&w->objects[i];
        if(role->id&&role->type==SUBSURFACE&&role->parent==parent){
            subsurface_hide(w,role,frame,ctx);subsurface_hide_children(w,role->attached,frame,ctx,depth+1);
        }
    }
}
static void toplevel_hide(struct orux_wl *w,struct orux_wl_object *s,orux_wl_frame frame,void *ctx){
    if(s)subsurface_hide_children(w,s->id,frame,ctx,0);
    if(s&&s->mapped){s->mapped=false;w->frame_surface=s->id;w->frame_layer=0;
        if(frame)frame(ctx,NULL,0,0,0,0,0,0,0,false,false);}
}
bool orux_wl_pointer_surface(struct orux_wl *w,uint32_t surface,int x,int y,bool inside,unsigned buttons,uint32_t time,orux_wl_emit emit,void *ctx){
    struct orux_wl_object *target=find(w,surface),*previous=find(w,w->pointer_focus);
    if(!previous||previous->type!=SURFACE){w->pointer_focus=0;w->buttons=0;}
    uint32_t desired=inside&&target&&target->type==SURFACE?surface:0;
    if(w->buttons&&w->pointer_focus)desired=w->pointer_focus; /* implicit grab */
    uint32_t fx=(uint32_t)((int64_t)x*256),fy=(uint32_t)((int64_t)y*256);
    struct orux_wl_object *chosen=find(w,desired);
    if(chosen&&(chosen->vp_current.source_set||chosen->vp_current.dest_set)&&chosen->vp_display_width&&chosen->vp_display_height){
        fx=viewport_coordinate(x,chosen->vp_clip_x,chosen->vp_geometry.logical_width,chosen->vp_display_width);
        fy=viewport_coordinate(y,chosen->vp_clip_y,chosen->vp_geometry.logical_height,chosen->vp_display_height);
    }
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)if(w->objects[i].id&&w->objects[i].type==POINTER){
        uint32_t id=w->objects[i].id;uint8_t p[16];
        if(w->pointer_focus&&w->pointer_focus!=desired){put(p,++w->serial);put(p+4,w->pointer_focus);if(!event(emit,ctx,id,1,p,8))return false;}
        if(desired&&w->pointer_focus!=desired){put(p,++w->serial);put(p+4,desired);put(p+8,fx);put(p+12,fy);if(!event(emit,ctx,id,0,p,16))return false;}
        if(desired){put(p,time);put(p+4,fx);put(p+8,fy);if(!event(emit,ctx,id,2,p,12))return false;
            for(unsigned b=0;b<3;b++)if((buttons^w->buttons)&(1u<<b)){
                put(p,++w->serial);input_serial(w,w->serial);put(p+4,time);put(p+8,272+b);put(p+12,(buttons&(1u<<b))?1u:0u);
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
        unsigned g=id,sl=u32(a+4); if(g<1||g>sizeof(types)/sizeof(*types)||!sl||sl>48) return false;
        unsigned padded=(sl+3)&~3u;
        unsigned version=u32(a+8+padded);
        if(argc!=16+padded||sl!=len(globals[g-1])+1||!version||version>versions[g-1]) return false;
        for(unsigned i=0;i<sl;i++) if(a[8+i]!=(uint8_t)globals[g-1][i]) return false;
        uint32_t object_id=u32(a+12+padded);
        struct orux_wl_object *bound_object=create(w,object_id,types[g-1]);
        if(!bound_object) return false;
        bound_object->version=(uint8_t)version;
        if(bound_object->type==DATA_MANAGER&&!w->clip_set)return false;
        if(bound_object->type==VIEWPORTER&&!w->snapshot_allocate)return false;
        if(bound_object->type==FOREIGN_MANAGER){
            if(!w->foreign_action)return false;
            if(++w->next_foreign_epoch==0)++w->next_foreign_epoch;
            bound_object->foreign_epoch=w->next_foreign_epoch;return true;
        }
        if(bound_object->type==OUTPUT)return output_info(bound_object,emit,ctx);
        if(bound_object->type==SEAT){
            if(!w->keymap_fd||!value(emit,ctx,object_id,0,3))return false;
            uint8_t name[16]={0};put(name,6);bytes(name+4,(const uint8_t *)"seat0",6);
            return version<2||event(emit,ctx,object_id,1,name,12);
        }
        return g!=2||(value(emit,ctx,object_id,0,0)&&value(emit,ctx,object_id,0,1));
    } else if(o->type==VIEWPORTER){
        if(op==0&&!argc)return destroy(o,emit,ctx);
        if(op==1&&argc==8){
            struct orux_wl_object *s=find(w,u32(a+4));
            if(!s||s->type!=SURFACE)return false;
            if(s->viewport_id)return viewport_error(emit,ctx,o->id,0,"surface already has viewport");
            struct orux_wl_object *vp=create(w,id,VIEWPORT);if(!vp)return false;
            vp->parent=s->id;s->viewport_id=id;return true;
        }
    } else if(o->type==VIEWPORT){
        struct orux_wl_object *s=find(w,o->parent);
        if(op==0&&!argc){
            if(s&&s->type==SURFACE&&s->viewport_id==o->id){s->viewport_id=0;s->vp_pending=(struct orux_vp_state){0};s->vp_dirty=true;}
            return destroy(o,emit,ctx);
        }
        if(!s||s->type!=SURFACE||s->viewport_id!=o->id)return viewport_error(emit,ctx,o->id,3,"surface no longer exists");
        if(op==1&&argc==16){
            if(!orux_vp_source(&s->vp_pending,(int32_t)id,(int32_t)u32(a+4),(int32_t)u32(a+8),(int32_t)u32(a+12)))return viewport_error(emit,ctx,o->id,0,"invalid source rectangle");
            s->vp_dirty=true;return true;
        }
        if(op==2&&argc==8){
            if(!orux_vp_destination(&s->vp_pending,(int32_t)id,(int32_t)u32(a+4)))return viewport_error(emit,ctx,o->id,0,"invalid destination size");
            s->vp_dirty=true;return true;
        }
    } else if(o->type==FOREIGN_MANAGER){
        if(op==0&&!argc)return event(emit,ctx,o->id,1,NULL,0)&&destroy(o,emit,ctx);
    } else if(o->type==FOREIGN_HANDLE){
        if(op==7&&!argc){
            if(!o->foreign_closed)for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
                struct orux_wl_object *m=&w->objects[i];
                if(m->id&&m->type==FOREIGN_MANAGER&&m->foreign_epoch==o->foreign_epoch)
                    for(unsigned j=0;j<ORUX_FOREIGN_WINDOWS;j++)if(!m->foreign_ignored[j]){m->foreign_ignored[j]=o->foreign_token;break;}
            }
            return destroy(o,emit,ctx);
        }
        if(o->foreign_closed)return true;
        if(op<=3&&!argc)return w->foreign_action&&w->foreign_action(ctx,o->foreign_token,op);
        if(op==4&&argc==4){struct orux_wl_object *seat=find(w,id);
            return seat&&seat->type==SEAT&&w->foreign_action&&w->foreign_action(ctx,o->foreign_token,op);}
        if(op==5&&!argc)return w->foreign_action&&w->foreign_action(ctx,o->foreign_token,op);
        if(op==6&&argc==20){
            struct orux_wl_object *surface=find(w,id);int32_t width=(int32_t)u32(a+12),height=(int32_t)u32(a+16);
            if(!surface||surface->type!=SURFACE||width<0||height<0)return false;
            o->foreign_surface=width||height?id:0;
            for(unsigned i=0;i<4;i++)o->foreign_rectangle[i]=(int32_t)u32(a+4+i*4);
            return true;
        }
    } else if(o->type==DATA_MANAGER){
        if(op==0&&argc==4){
            unsigned i=0;while(i<ORUX_WL_CLIP_SOURCES&&w->clip_sources[i].id)i++;
            if(i==ORUX_WL_CLIP_SOURCES||!create(w,id,DATA_SOURCE))return false;
            clear(&w->clip_sources[i],sizeof(w->clip_sources[i]));w->clip_sources[i].id=id;return true;
        }
        if(op==1&&argc==8){
            struct orux_wl_object *seat=find(w,u32(a+4));
            struct orux_wl_object *device=seat&&seat->type==SEAT?create(w,id,DATA_DEVICE):NULL;
            if(!device)return false;
            device->parent=seat->id;if(w->clip_sync)w->clip_sync(ctx);return true;
        }
    } else if(o->type==DATA_SOURCE){
        struct orux_wl_clip_source *src=clip_source(w,o->id);
        if(!src)return false;
        if(op==0){
            const char *mime;if(!wl_string(a,argc,false,&mime))return false;
            unsigned n=(unsigned)len(mime);
            if(n&&n<ORUX_WL_MIME_BYTES&&src->count<ORUX_WL_CLIP_MIMES&&!orux_wl_clipboard_has_mime(src,mime))
                bytes((uint8_t *)src->mime[src->count++],(const uint8_t *)mime,n+1);
            return true;
        }
        if(op==1&&!argc){
            if(w->clip_set&&!w->clip_set(ctx,o->id,0,true))return false;
            clear(src,sizeof(*src));return destroy(o,emit,ctx);
        }
    } else if(o->type==DATA_DEVICE){
        if(op==0&&argc==16){
            struct orux_wl_object *src=find(w,id),*origin=find(w,u32(a+4)),*icon=find(w,u32(a+8));
            if((id&&(!src||src->type!=DATA_SOURCE))||!origin||origin->type!=SURFACE||
               (u32(a+8)&&(!icon||icon->type!=SURFACE)))return false;
            /* Drag and drop is declined; selection transfer remains real. */
            return !id||orux_wl_clipboard_cancel(w,id,emit,ctx);
        }
        if(op==1&&argc==8){
            if(id&&!clip_source(w,id))return false;
            return !w->clip_set||w->clip_set(ctx,id,u32(a+4),false);
        }
    } else if(o->type==DATA_OFFER){
        if(op==0&&argc>=8){const char *mime;return wl_string(a+4,argc-4,true,&mime);}
        if(op==1){
            const char *mime;if(!wl_string(a,argc,false,&mime)||!w->fd_count||!w->fds[0].pipe)return false;
            bool ok=!o->clip_sent||!w->clip_receive||w->clip_receive(ctx,o->clip_token,mime,w->fds[0].pipe);
            pop_fd(w,ctx);return ok;
        }
        if(op==2&&!argc)return destroy(o,emit,ctx);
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
    } else if(o->type==SUBCOMPOSITOR){
        if(op==0&&!argc)return destroy(o,emit,ctx);
        if(op==1&&argc==12){
            struct orux_wl_object *child=find(w,u32(a+4)),*parent=find(w,u32(a+8));
            if(!child||!parent||child==parent||child->type!=SURFACE||parent->type!=SURFACE||child->parent)return false;
            struct orux_wl_object *at=parent;
            for(unsigned n=0;n<ORUX_WL_OBJECTS&&at;n++){
                if(at==child)return false;
                struct orux_wl_object *r=find(w,at->parent);
                at=r&&r->type==SUBSURFACE?find(w,r->parent):NULL;
            }
            struct orux_wl_object *role=create(w,id,SUBSURFACE);if(!role)return false;
            role->attached=child->id;role->parent=parent->id;role->sub_sync=true;child->parent=id;
            return true;
        }
    } else if(o->type==SUBSURFACE){
        struct orux_wl_object *child=find(w,o->attached);
        if(op==0&&!argc){
            subsurface_hide(w,o,frame,ctx);
            if(child){subsurface_hide_children(w,child->id,frame,ctx,0);child->parent=0;
                struct orux_wl_object *cached=find(w,child->sub_cached_buffer);
                if(cached&&cached->type==BUFFER&&cached->id!=o->sub_buffer&&!event(emit,ctx,cached->id,0,0,0))return false;
                queued_snapshot_drop(w,child);child->sub_cached_buffer=0;child->sub_cached_attach=false;
                child->vp_cached_dirty=false;child->cached_scale=0;}

            if(!subsurface_release(w,o,emit,ctx))return false;
            return destroy(o,emit,ctx);
        }
        if(!child||child->type!=SURFACE)return false;
        if(op==1&&argc==8){o->sub_next_x=(int32_t)id;o->sub_next_y=(int32_t)u32(a+4);o->sub_position_pending=true;return true;}
        if((op==2||op==3)&&argc==4){
            struct orux_wl_object *sibling=find(w,id);
            if(!sibling||sibling==child||sibling->type!=SURFACE)return false;
            struct orux_wl_object *r=find(w,sibling->parent);
            if(id!=o->parent&&(!r||r->type!=SUBSURFACE||r->parent!=o->parent))return false;
            o->sub_next_below=id==o->parent?op==3:r->sub_below;o->sub_stack_pending=true;return true;
        }
        if((op==4||op==5)&&!argc){
            o->sub_sync=op==4;
            return op==4||subsurface_synced(w,o)||!o->sub_cached||subsurface_apply(w,o,emit,frame,ctx);
        }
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
        pool->pixels=w->fds[0].pixels;pool->capacity=size;pool->backing_capacity=w->fds[0].size;
        pop_fd(w,ctx);return true;
    } else if(o->type==POOL) {
        if(op==1&&!argc) return destroy(o,emit,ctx);
        if(op==0&&argc==24) {
            unsigned off=u32(a+4),width=u32(a+8),height=u32(a+12),stride=u32(a+16),format=u32(a+20);
            if(!width||!height||width>4096||height>4096||stride<width*4u||format>1||
               off>o->capacity||stride>(o->capacity-off)/height) return false;
            struct orux_wl_object *b=create(w,id,BUFFER); if(!b) return false;
            b->pixels=o->pixels+off;b->width=width;b->height=height;b->stride=stride;b->capacity=o->capacity-off;b->format=format;return true;
        }
        if(op==2&&argc==4){if(id<o->capacity||id>o->backing_capacity)return false;o->capacity=id;return true;}
    } else if(o->type==BUFFER&&op==0&&!argc) return destroy(o,emit,ctx);
    else if(o->type==SURFACE) {
        if(op==0&&!argc){
            /* Client destroyed its surface proxy before this request.
               Clear focus before the hide callback can restore another
               window, so no event references the removed proxy. */
            if(w->pointer_focus==o->id){w->pointer_focus=0;w->buttons=0;}
            if(w->focused==o->id)w->focused=0;
            struct orux_wl_object *role=find(w,o->parent);
            if(role&&role->type==SUBSURFACE){subsurface_hide(w,role,frame,ctx);if(!subsurface_release(w,role,emit,ctx))return false;role->attached=0;}
            else toplevel_hide(w,o,frame,ctx);
            subsurface_hide_children(w,o->id,frame,ctx,0);
            /* The client initiated wl_surface.destroy. Its proxy can already
               be gone; never queue a keyboard/pointer leave referring to that
               dead surface after the corresponding delete_id. */
            if(w->pointer_focus==o->id){w->pointer_focus=0;w->buttons=0;}
            if(w->focused==o->id)w->focused=0;
            struct orux_wl_object *vp=find(w,o->viewport_id);if(vp&&vp->type==VIEWPORT)vp->parent=0;
            surface_snapshot_drop(w,o);queued_snapshot_drop(w,o);
            return frame_callbacks(w,o,false,emit,ctx)&&destroy(o,emit,ctx);
        }
        if(op==1&&argc==12) {struct orux_wl_object *b=find(w,id); if(id&&(!b||b->type!=BUFFER)) return false;o->attached=id;o->pending_attach=true;return true;}
        if(op==2&&argc==16) return true;
        if(op==3&&argc==4)return frame_request(w,o,id);
        if((op==4||op==5)&&argc==4) {struct orux_wl_object *r=find(w,id);return !id||(r&&r->type==REGION);}
        if(op==6&&!argc) {
            if(!frame_commit_callbacks(w,o))return false;
            struct orux_wl_object *role=o->parent?find(w,o->parent):0;
            if(role&&role->type==SUBSURFACE){
                if(o->vp_dirty){o->vp_cached=o->vp_pending;o->vp_cached_dirty=true;o->vp_dirty=false;}
                if(o->pending_scale){o->cached_scale=o->pending_scale;o->pending_scale=0;}
                if(!subsurface_stage(w,role,o,emit,ctx))return false;
                const struct orux_vp_state *vp=o->vp_cached_dirty?&o->vp_cached:&o->vp_current;
                unsigned scale=o->cached_scale?o->cached_scale:o->scale;
                unsigned bw=o->width,bh=o->height;
                if(o->sub_cached_attach){
                    if(w->snapshot_allocate){bw=o->sub_snapshot.width;bh=o->sub_snapshot.height;}
                    else{struct orux_wl_object *b=find(w,o->sub_cached_buffer);bw=b?b->width:0;bh=b?b->height:0;}
                }
                struct orux_vp_geometry pending_geo;
                if(!viewport_resolve(vp,bw,bh,scale,&pending_geo,emit,ctx,o->viewport_id))return false;
                role->sub_cached=true;
                if(subsurface_synced(w,role))return true;
                return subsurface_apply(w,role,emit,frame,ctx)&&subsurface_children(w,o->id,emit,frame,ctx,0);
            }
            bool vp_changed=o->vp_dirty;
            if(vp_changed){o->vp_current=o->vp_pending;o->vp_dirty=false;}
            if(o->pending_scale){o->scale=o->pending_scale;o->pending_scale=0;
                if(o->vp_current.source_set||o->vp_current.dest_set)vp_changed=true;}
            const struct orux_wl_object *new_buffer=o->attached?find(w,o->attached):NULL;
            if(o->attached&&(!new_buffer||new_buffer->type!=BUFFER))return false;
            if(o->pending_attach){
                if(!surface_viewport(o,new_buffer,emit,ctx))return false;
                if(!surface_snapshot(w,o,new_buffer))return viewport_error(emit,ctx,1,2,"viewport snapshot budget exhausted");
            }else if(vp_changed&&o->pixels&&!surface_viewport(o,o,emit,ctx))return false;
            bool layer=role&&role->type==LAYER_SURFACE;
            struct orux_wl_object *xdg_child=role&&role->type==XDG_SURFACE?find(w,role->parent):NULL;
            bool popup=xdg_child&&xdg_child->type==XDG_POPUP;
            if(popup&&o->pending_attach&&!o->attached){popup_hide(w,xdg_child,frame,ctx);o->pending_attach=false;return true;}
            if(xdg_child&&xdg_child->type==TOPLEVEL&&o->pending_attach&&!o->attached){toplevel_hide(w,o,frame,ctx);o->pending_attach=false;return true;}
            if(o->parent&&!o->configured) {
                if(!role)return false;
                uint8_t cfg[12]={0};
                if(layer) {
                    put(cfg,++w->serial);put(cfg+4,bound(role->width,800));put(cfg+8,bound(role->height,600));
                    role->callback=w->serial;
                    if(!event(emit,ctx,role->id,0,cfg,12))return false;
                } else if(popup){
                    if(o->attached||!popup_configure(w,role,xdg_child,emit,ctx))return false;
                } else {
                    if(role->type!=XDG_SURFACE||!role->parent||!xdg_child||xdg_child->type!=TOPLEVEL)return false;
                    if(!configure_toplevel(w,role,xdg_child,emit,ctx))return false;
                }
                o->configured=1;
            }
            if(xdg_child&&xdg_child->type==TOPLEVEL&&xdg_child->decoration_acked){
                xdg_child->decoration_effective=xdg_child->decoration_acked;
                xdg_child->decoration_acked=0;
            }
            if(o->attached||(vp_changed&&o->pixels)) {
                const struct orux_wl_object *b=o->attached?new_buffer:o;
                if(!o->entered) {
                    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++) if(w->objects[i].id&&w->objects[i].type==OUTPUT) {
                        if(!value(emit,ctx,o->id,0,w->objects[i].id))return false;
                        o->entered=1;break;
                    }
                }
                if(frame&&!o->cursor_surface) {
                    bool was_mapped=o->mapped,called=false;
                    unsigned width=layer?bound(role->width,800):800,height=layer?bound(role->height,600):600;
                    unsigned x=0,y=0;
                    if(layer)layer_geometry(role,&x,&y,&width,&height);
                    if(popup){
                        /* The configure geometry is relative to the actual parent,
                           but the compositor paints in output coordinates. */
                        x=placement(xdg_child->popup_x,800);y=placement(xdg_child->popup_y,600);
                        width=xdg_child->width;height=xdg_child->height;
                        if(xdg_child->popup_grab&&!orux_wl_focus(w,o->id,emit,ctx))return false;
                        xdg_child->mapped=true;
                    }
                    clear(w->frame_title,sizeof(w->frame_title));
                    w->frame_decoration=ORUX_WL_CSD;
                    if(!layer&&!popup&&role&&role->type==XDG_SURFACE){
                        struct orux_wl_object *top=find(w,role->parent);
                        if(top){bytes((uint8_t *)w->frame_title,(const uint8_t *)top->title,sizeof(w->frame_title));
                            if(top->decoration_effective==ORUX_WL_SSD)w->frame_decoration=ORUX_WL_SSD;
                        }
                    }
                    if(!layer&&!popup&&role&&role->type==XDG_SURFACE&&!o->mapped){
                        o->mapped=true;
                        /* The native compositor chooses globally across clients.
                           Standalone wire users may retain local auto-focus. */
                        if(!w->external_focus&&!orux_wl_focus(w,o->id,emit,ctx))return false;
                    }
                    w->frame_surface=o->id;w->frame_layer=popup?3:layer?role->layer:0;
                    frame_crop(w,o);viewport_display(o,width,height,0,0);
                    if(popup){
                        int64_t px=xdg_child->popup_x,py=xdg_child->popup_y;
                        int64_t right=px+width,bottom=py+height;
                        unsigned vx=placement((int)px,800),vy=placement((int)py,600);
                        unsigned ex=right>800?800:right<0?0:(unsigned)right;
                        unsigned ey=bottom>600?600:bottom<0?0:(unsigned)bottom;
                        if(ex>vx&&ey>vy){
                            viewport_display(o,width,height,(unsigned)(vx-px),(unsigned)(vy-py));
                            unsigned sx=((unsigned)(vx-px)*b->width/width),sy=((unsigned)(vy-py)*b->height/height);
                            unsigned sx1=((unsigned)(ex-px)*b->width/width),sy1=((unsigned)(ey-py)*b->height/height);
                            if(w->frame_cropped){
                                frame_clip(w,(unsigned)(vx-px),(unsigned)(vy-py),(unsigned)(ex-px),(unsigned)(ey-py),width,height);
                                frame_begin(w);called=true;frame(ctx,b->pixels,b->width,b->height,b->stride,vx,vy,ex-vx,ey-vy,true,b->format==1);
                            }else if(sx1>sx&&sy1>sy){frame_begin(w);called=true;frame(ctx,b->pixels+(size_t)sy*b->stride+sx*4,sx1-sx,sy1-sy,b->stride,
                                                   vx,vy,ex-vx,ey-vy,true,b->format==1);}
                        }
                    }else{frame_begin(w);called=true;frame(ctx,b->pixels,b->width,b->height,b->stride,x,y,width,height,layer,b->format==1);}
                    w->frame_cropped=false;
                    if(called&&!w->frame_result){o->mapped=was_mapped;return viewport_error(emit,ctx,1,2,"surface backing rejected");}
                }
                if(o->attached&&!event(emit,ctx,b->id,0,0,0)) return false;
                o->attached=0;
            }
            o->pending_attach=false;
            if(!frame_callbacks(w,o,true,emit,ctx))return false;
            return subsurface_children(w,o->id,emit,frame,ctx,0);
        }
        if(op==7&&argc==4&&o->version>=2)return id==0; /* normal transform */
        if(op==8&&argc==4&&o->version>=3&&id>=1&&id<=4){o->pending_scale=id;return true;}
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
        if(op==5&&argc==4){struct orux_wl_object *p=find(w,id);
            struct orux_wl_object *xdg=p&&p->type==XDG_POPUP?find(w,p->parent):NULL;
            struct orux_wl_object *child=xdg?find(w,xdg->attached):NULL;
            if(!p||!child||p->popup_parent||child->configured)return false;
            p->popup_parent=surface->id;return true;}
        if(op==8&&argc==4&&o->version>=2&&id<=3){o->layer=id;surface->configured=0;return true;}
        if(op==6&&argc==4)return id&&id==o->callback;
        if(op==7&&!argc){surface->parent=0;return destroy(o,emit,ctx);}
    } else if(o->type==DECORATION_MANAGER) {
        if(op==0&&!argc)return destroy(o,emit,ctx);
        if(op==1&&argc==8){
            struct orux_wl_object *top=find(w,u32(a+4));
            struct orux_wl_object *xdg=top&&top->type==TOPLEVEL?find(w,top->parent):NULL;
            struct orux_wl_object *s=xdg?find(w,xdg->attached):NULL;
            if(!s||top->decoration_id||s->mapped||s->attached)return false;
            struct orux_wl_object *d=create(w,id,DECORATION);if(!d)return false;
            d->parent=top->id;top->decoration_id=id;top->decoration_requested=ORUX_WL_CSD;
            if(s->configured)return configure_toplevel(w,xdg,top,emit,ctx);
            return true;
        }
    } else if(o->type==DECORATION){
        struct orux_wl_object *top=find(w,o->parent);
        struct orux_wl_object *xdg=top&&top->type==TOPLEVEL?find(w,top->parent):NULL;
        struct orux_wl_object *s=xdg?find(w,xdg->attached):NULL;
        if(!s||top->decoration_id!=o->id)return false;
        if(op==0&&!argc){
            top->decoration_id=0;top->decoration_sent=0;top->decoration_serial=0;
            top->decoration_requested=top->decoration_acked=ORUX_WL_CSD;
            return destroy(o,emit,ctx);
        }
        if((op==1&&argc==4&&(id==ORUX_WL_CSD||id==ORUX_WL_SSD))||(op==2&&!argc)){
            unsigned mode=op==1?id:ORUX_WL_CSD;
            if(top->decoration_requested==mode)return true;
            top->decoration_requested=(uint8_t)mode;
            return !s->configured||configure_toplevel(w,xdg,top,emit,ctx);
        }
    } else if(o->type==XDG_BASE) {
        if(op==0&&!argc) return destroy(o,emit,ctx);
        if(op==1&&argc==4)return create(w,id,XDG_POSITIONER)!=NULL;
        if(op==2&&argc==8) {
            struct orux_wl_object *surf=find(w,u32(a+4));
            if(!surf||surf->type!=SURFACE||surf->parent) return false;
            struct orux_wl_object *xdg=create(w,id,XDG_SURFACE);if(!xdg)return false;
            xdg->attached=surf->id;surf->parent=id;return true;
        }
        if(op==3&&argc==4) return true;
    } else if(o->type==XDG_POSITIONER) {
        if(op==0&&!argc)return destroy(o,emit,ctx);
        if(op==1&&argc==8&&id>0&&id<=800&&u32(a+4)>0&&u32(a+4)<=600){o->width=id;o->height=u32(a+4);return true;}
        if(op==2&&argc==16){
            int32_t ax=(int32_t)id,ay=(int32_t)u32(a+4),aw=(int32_t)u32(a+8),ah=(int32_t)u32(a+12);
            if(ax< -4096||ax>4096||ay< -4096||ay>4096||aw<=0||aw>4096||ah<=0||ah>4096)return false;
            o->position.ax=ax;o->position.ay=ay;o->position.aw=aw;o->position.ah=ah;return true;}
        if(op==3&&argc==4&&id<=8){o->position.anchor=id;return true;}
        if(op==4&&argc==4&&id<=8){o->position.gravity=id;return true;}
        if(op==5&&argc==4&&id<=63){o->position.constraint=id;return true;}
        if(op==6&&argc==8){int32_t ox=(int32_t)id,oy=(int32_t)u32(a+4);
            if(ox< -4096||ox>4096||oy< -4096||oy>4096)return false;
            o->position.ox=ox;o->position.oy=oy;return true;}
    } else if(o->type==XDG_SURFACE) {
        if(op==0&&!argc) {struct orux_wl_object *s=find(w,o->attached);if(s)s->parent=0;return destroy(o,emit,ctx);}
        if(op==1&&argc==4&&!o->parent) {struct orux_wl_object *t=create(w,id,TOPLEVEL);if(!t)return false;t->parent=o->id;t->decoration_effective=ORUX_WL_CSD;o->parent=id;return true;}
        if(op==2&&argc==12&&!o->parent){
            struct orux_wl_object *parent=find(w,u32(a+4)),*pos=find(w,u32(a+8));
            if((u32(a+4)&&(!parent||parent->type!=XDG_SURFACE||!parent->parent||parent==o))||
               !pos||pos->type!=XDG_POSITIONER||!pos->width||!pos->height||!pos->position.aw||!pos->position.ah)return false;
            struct orux_wl_object *p=create(w,id,XDG_POPUP);if(!p)return false;
            p->parent=o->id;p->popup_parent=parent?parent->attached:0;p->position=pos->position;
            p->width=pos->width;p->height=pos->height;o->parent=id;return true;
        }
        if(op==3&&argc==16){
            int32_t x=(int32_t)id,y=(int32_t)u32(a+4),width=(int32_t)u32(a+8),height=(int32_t)u32(a+12);
            if(x< -4096||x>4096||y< -4096||y>4096||width<=0||height<=0)return false;
            o->geometry_x=x;o->geometry_y=y;return true;}
        if(op==4&&argc==4&&id&&id<=w->serial){
            struct orux_wl_object *top=find(w,o->parent);
            if(top&&top->type==TOPLEVEL&&top->decoration_serial&&id==top->decoration_serial){
                top->decoration_acked=top->decoration_sent;top->decoration_serial=0;
            }
            return true;
        }
    } else if(o->type==XDG_POPUP){
        struct orux_wl_object *xdg=find(w,o->parent);
        if(op==0&&!argc){popup_hide(w,o,frame,ctx);if(xdg)xdg->parent=0;
            if(xdg&&w->focused==xdg->attached&&!orux_wl_focus(w,o->popup_parent,emit,ctx))return false;
            return destroy(o,emit,ctx);}
        if(op==1&&argc==8&&xdg&&!o->mapped){struct orux_wl_object *seat=find(w,id);unsigned serial=u32(a+4);
            if(!seat||seat->type!=SEAT||!serial||serial>w->serial)return false;
            o->popup_grab=true;return true;}
    } else if(o->type==TOPLEVEL) {
        if(op==0&&!argc) {if(o->decoration_id)return false;struct orux_wl_object *xdg=find(w,o->parent);if(xdg){toplevel_hide(w,find(w,xdg->attached),frame,ctx);xdg->parent=0;}return destroy(o,emit,ctx);}
        if((op==2||op==3)&&argc>=8) {
            unsigned sl=id;if(!sl||sl>argc-4||argc!=4+((sl+3)&~3u)||a[4+sl-1])return false;
            char *dst=op==2?o->title:o->app_id;
            unsigned count=sl-1;if(count>=sizeof(o->title))count=sizeof(o->title)-1;
            while(count&&(a[4+count]&0xc0)==0x80)--count;
            bytes((uint8_t *)dst,a+4,count);dst[count]=0;
            return true;
        }
        if(op==1&&argc==4) return id==0||(find(w,id)&&find(w,id)->type==TOPLEVEL);
        /* xdg_toplevel.show_window_menu/move/resize are valid v1 requests.
         * The fixed-size desktop policy may decline interactive geometry
         * operations (including stale serials) without killing the client.
         * Validate wire length, the local seat and resize edge enum; never
         * grant focus or move another client's surface on this path. */
        if((op==4&&argc==16)||(op==5&&argc==8)||(op==6&&argc==12)){
            struct orux_wl_object *seat=find(w,id);
            if(!seat||seat->type!=SEAT)return false;
            if(op==6){unsigned edge=u32(a+8);
                if(edge!=0&&edge!=1&&edge!=2&&edge!=4&&edge!=5&&edge!=6&&edge!=8&&edge!=9&&edge!=10)return false;}
            return true;
        }
        if((op==7||op==8)&&argc==8) return true;
        if((op==9||op==10||op==13)&&!argc){
            struct orux_wl_object *xdg=find(w,o->parent);
            if(!xdg||xdg->type!=XDG_SURFACE)return false;
            unsigned action=op==9?ORUX_WL_MAXIMIZE:op==10?ORUX_WL_UNMAXIMIZE:ORUX_WL_MINIMIZE;
            if(w->window_action)return w->window_action(ctx,xdg->attached,action);
            return true; /* compositor can decline a request */
        }
        /* Fullscreen is not implemented; accept valid requests but do not
           advertise fullscreen state or pretend to alter geometry. */
        if(op==11&&argc==4)return !id||(find(w,id)&&find(w,id)->type==OUTPUT);
        if(op==12&&!argc)return true;
    }
    return false;
}
bool orux_wl_feed_fds(struct orux_wl *w,const uint8_t *data,size_t size,
                       const struct orux_wl_fd *fds,unsigned count,orux_wl_emit emit,orux_wl_frame frame,void *ctx) {
    /* Stream ancillary descriptors are ordered independently of message byte
       boundaries; a single sendmsg may supply several future pool requests. */
    if(w->failed||size>ORUX_WL_WIRE-w->length||count>ORUX_WL_FDS-w->fd_count||(count&&!fds)) return false;
    for(unsigned i=0;i<count;i++)if(fds[i].pipe?(!w->pipe_hold||!w->pipe_release):(!fds[i].pixels||!fds[i].size))return false;
    unsigned acquired=0;
    for(;acquired<count;acquired++){
        if(fds[acquired].pipe&&!w->pipe_hold(ctx,fds[acquired].pipe)){
            for(unsigned j=0;j<acquired;j++)if(fds[j].pipe)w->pipe_release(ctx,fds[j].pipe);
            return false;
        }
    }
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
    struct orux_wl_fd one={.pixels=fd,.size=fd_size};
    return orux_wl_feed_fds(w,data,size,fd?&one:0,fd?1:0,emit,frame,ctx);
}
