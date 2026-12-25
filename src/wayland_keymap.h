/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WAYLAND_KEYMAP_H
#define ORUX_WAYLAND_KEYMAP_H
#include <stddef.h>
#include <stdint.h>
#include "wayland-keymap-data.h"

/* The dictionary is generated and checked with the same XKB source text
 * formerly sent on the wire. Size includes the required terminating NUL. */
static size_t orux_wl_keymap_build(unsigned index, uint8_t *out, size_t capacity) {
    if(index>=ORUX_WL_KEYMAP_COUNT||!out||!capacity)return 0;
    size_t used=0;
    for(uint32_t i=orux_wl_keymap_layouts[index];i<orux_wl_keymap_layouts[index+1];++i){
        unsigned line=orux_wl_keymap_sequence[i];
        uint32_t begin=orux_wl_keymap_offsets[line],end=orux_wl_keymap_offsets[line+1];
        size_t n=end-begin;
        if(n>=capacity-used)return 0;
        for(size_t j=0;j<n;++j)out[used+j]=(uint8_t)orux_wl_keymap_lines[begin+j];
        used+=n;
    }
    out[used]=0;
    return used+1;
}
#endif
