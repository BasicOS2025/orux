/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WAYLAND_H
#define ORUX_WAYLAND_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "wayland_viewport.h"
/* A native, bounded Wayland v1 SHM compositor. No Linux server or libraries. */
enum { ORUX_WL_OBJECTS=128, ORUX_WL_WIRE=4096, ORUX_WL_FDS=16 };
enum { ORUX_WL_CSD=1, ORUX_WL_SSD=2 };
enum { ORUX_WL_MAXIMIZED=1, ORUX_WL_MINIMIZED=2 };
enum { ORUX_WL_MAXIMIZE, ORUX_WL_UNMAXIMIZE, ORUX_WL_MINIMIZE, ORUX_WL_RESTORE };
typedef bool (*orux_wl_window_action)(void *,uint32_t,unsigned);
enum { ORUX_WL_CLIP_SOURCES=8, ORUX_WL_CLIP_MIMES=16, ORUX_WL_MIME_BYTES=96 };
struct orux_wl_clip_source { uint32_t id;unsigned count;char mime[ORUX_WL_CLIP_MIMES][ORUX_WL_MIME_BYTES]; };
typedef bool (*orux_wl_clip_set)(void *,uint32_t,uint32_t,bool);
typedef bool (*orux_wl_clip_receive)(void *,uint64_t,const char *,unsigned);
typedef void (*orux_wl_clip_sync)(void *);
typedef bool (*orux_wl_pipe_hold)(void *,unsigned);
typedef void (*orux_wl_pipe_release)(void *,unsigned);
enum { ORUX_FOREIGN_MAX=1,ORUX_FOREIGN_MIN=2,ORUX_FOREIGN_ACTIVE=4,ORUX_FOREIGN_WINDOWS=8 };
enum { ORUX_FOREIGN_ACTIVATE=4,ORUX_FOREIGN_CLOSE=5 };
struct orux_wl_foreign_window {uint64_t token;char title[96],app_id[96];unsigned state;bool visible;};
typedef bool (*orux_wl_foreign_action)(void *,uint64_t,unsigned);
typedef bool (*orux_wl_emit_fd)(void *);
struct orux_wl_position { int32_t ax,ay,aw,ah,ox,oy; uint32_t anchor,gravity,constraint; };
struct orux_wl_snapshot {const uint8_t *pixels;size_t capacity;uint32_t width,height,stride,format;};
struct orux_wl_object {
    uint32_t id, parent, attached, callback, frame_committed, offset, width, height, stride;
    uint32_t anchor, scale, layer, format;
    int32_t exclusive_zone;
    int32_t margins[4];
    struct orux_wl_position position;
    int32_t popup_x,popup_y,geometry_x,geometry_y;
    unsigned popup_parent;
    uint32_t decoration_id, decoration_serial;
    uint8_t decoration_requested, decoration_sent, decoration_acked, decoration_effective;
    bool pending_attach,mapped,popup_grab,window_maximized,window_minimized;
    int32_t sub_x,sub_y,sub_next_x,sub_next_y;
    uint32_t sub_buffer;
    bool sub_sync,sub_cached,sub_position_pending,sub_below,sub_next_below,sub_stack_pending;
    uint8_t type, configured, version, entered, keyboard_interactivity,cursor_surface;
    const uint8_t *pixels;
    size_t capacity,backing_capacity;
    uint64_t clip_token;bool clip_sent;
    uint64_t foreign_token,foreign_epoch,foreign_ignored[ORUX_FOREIGN_WINDOWS];
    unsigned foreign_state,foreign_output;bool foreign_sent,foreign_closed;
    int32_t foreign_rectangle[4];unsigned foreign_surface;
    char title[96],app_id[96];
    struct orux_vp_state vp_pending,vp_current,vp_cached;
    struct orux_vp_geometry vp_geometry;
    uint32_t viewport_id;bool vp_dirty,vp_cached_dirty;
    unsigned pending_scale,cached_scale;
    unsigned vp_display_width,vp_display_height,vp_clip_x,vp_clip_y;
    struct orux_wl_snapshot sub_snapshot;
    uint32_t sub_cached_buffer;bool sub_cached_attach;
};
struct orux_wl_fd { const uint8_t *pixels; size_t size;unsigned pipe; };
struct orux_wl {
    struct orux_wl_object objects[ORUX_WL_OBJECTS];
    uint8_t pending[ORUX_WL_WIRE];
    unsigned length,serial;
    uint32_t frame_time_ms;
    uint32_t focused,pointer_focus,buttons,locked_mods;
    uint8_t keys[256];
    unsigned keymap_size;
    orux_wl_emit_fd keymap_fd;
    orux_wl_window_action window_action;
    orux_wl_clip_set clip_set;
    orux_wl_clip_receive clip_receive;
    orux_wl_clip_sync clip_sync;
    orux_wl_pipe_hold pipe_hold;
    orux_wl_pipe_release pipe_release;
    struct orux_wl_clip_source clip_sources[ORUX_WL_CLIP_SOURCES];
    uint32_t input_serials[8],input_serial_next,next_server_id;
    uint64_t next_foreign_epoch;orux_wl_foreign_action foreign_action;
    unsigned error_object,error_type,error_opcode,error_size;
    uint32_t frame_surface,frame_layer;
    uint8_t frame_decoration;
    struct orux_wl_fd fds[ORUX_WL_FDS];
    unsigned fd_count;
    bool failed,external_focus;
    char frame_title[96];
    void *(*snapshot_allocate)(size_t);
    void (*snapshot_release)(void *,size_t);
    size_t snapshot_bytes;
    struct orux_vp_geometry frame_viewport;
    bool frame_cropped,frame_result_required,frame_result;
};
typedef bool (*orux_wl_emit)(void *,const uint8_t *,size_t);
typedef void (*orux_wl_frame)(void *,const uint8_t *,unsigned,unsigned,unsigned,
                              unsigned,unsigned,unsigned,unsigned,bool,bool);
void orux_wl_init(struct orux_wl *);
void orux_wl_viewport_enable(struct orux_wl *,void *(*)(size_t),void (*)(void *,size_t));
void orux_wl_release_surfaces(struct orux_wl *);
void orux_wl_require_frame_result(struct orux_wl *,bool);
void orux_wl_report_frame_result(struct orux_wl *,bool);
void orux_wl_external_focus(struct orux_wl *,bool);
void orux_wl_window_actions(struct orux_wl *,orux_wl_window_action);
void orux_wl_clipboard_enable(struct orux_wl *,orux_wl_clip_set,orux_wl_clip_receive,orux_wl_clip_sync,orux_wl_pipe_hold,orux_wl_pipe_release);
const struct orux_wl_clip_source *orux_wl_clipboard_source(const struct orux_wl *,uint32_t);
bool orux_wl_clipboard_has_mime(const struct orux_wl_clip_source *,const char *);
bool orux_wl_clipboard_selection(struct orux_wl *,bool,uint64_t,const struct orux_wl_clip_source *,orux_wl_emit,void *);
bool orux_wl_clipboard_send(struct orux_wl *,uint32_t,const char *,orux_wl_emit,void *);
bool orux_wl_clipboard_cancel(struct orux_wl *,uint32_t,orux_wl_emit,void *);
bool orux_wl_clipboard_serial(const struct orux_wl *,uint32_t);
void orux_wl_release_pending_fds(struct orux_wl *,void *);
void orux_wl_foreign_enable(struct orux_wl *,orux_wl_foreign_action);
bool orux_wl_foreign_sync(struct orux_wl *,const struct orux_wl_foreign_window *,unsigned,orux_wl_emit,void *);
bool orux_wl_toplevel_info(struct orux_wl *,uint32_t,const char **,const char **);
void orux_wl_grow_shm(struct orux_wl *,const uint8_t *,size_t);
void orux_wl_set_frame_time(struct orux_wl *,uint32_t);
void orux_wl_seat_enable(struct orux_wl *,unsigned,orux_wl_emit_fd);
bool orux_wl_focus(struct orux_wl *,uint32_t,orux_wl_emit,void *);
bool orux_wl_key(struct orux_wl *,unsigned,bool,uint32_t,orux_wl_emit,void *);
bool orux_wl_pointer(struct orux_wl *,int,int,bool,unsigned,uint32_t,orux_wl_emit,void *);
bool orux_wl_pointer_surface(struct orux_wl *,uint32_t,int,int,bool,unsigned,uint32_t,orux_wl_emit,void *);
bool orux_wl_layer_keyboard(struct orux_wl *,uint32_t);
uint32_t orux_wl_toplevel_root(struct orux_wl *,uint32_t);
unsigned orux_wl_toplevel_state(struct orux_wl *,uint32_t);
bool orux_wl_toplevel_change(struct orux_wl *,uint32_t,unsigned,orux_wl_emit,void *);
bool orux_wl_toplevel_close(struct orux_wl *,uint32_t,orux_wl_emit,void *);
bool orux_wl_feed_fds(struct orux_wl *,const uint8_t *,size_t,
                       const struct orux_wl_fd *,unsigned,orux_wl_emit,orux_wl_frame,void *);
bool orux_wl_feed(struct orux_wl *,const uint8_t *,size_t,
                  const uint8_t *,size_t,orux_wl_emit,orux_wl_frame,void *);
#endif
