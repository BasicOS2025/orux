/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WAYLAND_H
#define ORUX_WAYLAND_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* A native, bounded Wayland v1 SHM compositor. No Linux server or libraries. */
enum { ORUX_WL_OBJECTS=128, ORUX_WL_WIRE=4096, ORUX_WL_FDS=16 };
enum { ORUX_WL_CSD=1, ORUX_WL_SSD=2 };
enum { ORUX_WL_MAXIMIZED=1, ORUX_WL_MINIMIZED=2 };
enum { ORUX_WL_MAXIMIZE, ORUX_WL_UNMAXIMIZE, ORUX_WL_MINIMIZE, ORUX_WL_RESTORE };
typedef bool (*orux_wl_window_action)(void *,uint32_t,unsigned);
typedef bool (*orux_wl_emit_fd)(void *);
struct orux_wl_position { int32_t ax,ay,aw,ah,ox,oy; uint32_t anchor,gravity,constraint; };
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
    char title[96];
};
struct orux_wl_fd { const uint8_t *pixels; size_t size; };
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
    unsigned error_object,error_type,error_opcode,error_size;
    uint32_t frame_surface,frame_layer;
    uint8_t frame_decoration;
    struct orux_wl_fd fds[ORUX_WL_FDS];
    unsigned fd_count;
    bool failed,external_focus;
    char frame_title[96];
};
typedef bool (*orux_wl_emit)(void *,const uint8_t *,size_t);
typedef void (*orux_wl_frame)(void *,const uint8_t *,unsigned,unsigned,unsigned,
                              unsigned,unsigned,unsigned,unsigned,bool,bool);
void orux_wl_init(struct orux_wl *);
void orux_wl_external_focus(struct orux_wl *,bool);
void orux_wl_window_actions(struct orux_wl *,orux_wl_window_action);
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
