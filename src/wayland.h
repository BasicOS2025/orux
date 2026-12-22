/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WAYLAND_H
#define ORUX_WAYLAND_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* A native, bounded Wayland v1 SHM compositor. No Linux server or libraries. */
enum { ORUX_WL_OBJECTS=64, ORUX_WL_WIRE=4096 };
struct orux_wl_object {
    uint32_t id, parent, attached, callback, offset, width, height, stride;
    uint32_t anchor, scale, layer, format;
    int32_t exclusive_zone;
    int32_t margins[4];
    uint8_t type, configured, version, entered, keyboard_interactivity;
    const uint8_t *pixels;
    size_t capacity;
    char title[96];
};
struct orux_wl {
    struct orux_wl_object objects[ORUX_WL_OBJECTS];
    uint8_t pending[ORUX_WL_WIRE];
    unsigned length,serial;
    unsigned error_object,error_type,error_opcode,error_size;
    const uint8_t *fd_pixels;
    size_t fd_size;
    bool failed;
    char frame_title[96];
};
typedef bool (*orux_wl_emit)(void *,const uint8_t *,size_t);
typedef void (*orux_wl_frame)(void *,const uint8_t *,unsigned,unsigned,unsigned,
                              unsigned,unsigned,unsigned,unsigned,bool,bool);
void orux_wl_init(struct orux_wl *);
bool orux_wl_feed(struct orux_wl *,const uint8_t *,size_t,
                  const uint8_t *,size_t,orux_wl_emit,orux_wl_frame,void *);
#endif
