/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_MAP_H
#define ORUX_WIN_MAP_H
#include "win_security.h"
#include <stdbool.h>

enum { WIN_MAP_MAX_ARGS=6 };
void win_map_reset(uint8_t *arena,size_t capacity,const size_t *occupied,uint64_t base,bool wide);
size_t win_map_image_limit(void);
size_t win_map_backing_floor(void);
void win_map_child_reservation(size_t offset,size_t bytes);
size_t win_map_child_workspace(void);
enum win_view_kind { VIEW_SECTION, VIEW_STACK, VIEW_LOCAL, VIEW_ENV, VIEW_HEAP, VIEW_VIRTUAL, VIEW_STRING, VIEW_TEB };
uint64_t win_map_private(size_t size,enum win_view_kind kind);
bool win_map_release(uint64_t address,enum win_view_kind kind);
uint64_t win_map_stack(size_t size);
void win_map_stack_release(uint64_t address);
uint8_t *win_map_memory(uint64_t address,size_t size,bool write,size_t *available);
unsigned win_map_import(const char *name);
unsigned win_map_arity(unsigned id);
uint64_t win_map_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
uint64_t win_map_duplicate(uint64_t value,uint32_t rights,bool same,uint32_t *error);
bool win_map_close(uint64_t handle);
unsigned win_map_handle_count(void);
const char *win_map_path(uint64_t address);
size_t win_map_bytes(void);
enum virtual_op { VM_ALLOC,VM_FREE,VM_PROTECT,VM_QUERY,VM_DISCARD };
uint64_t win_virtual(enum virtual_op,const struct win_guest *,const uint64_t *,uint32_t *);
bool win_virtual_code(uint64_t address,size_t length);
#endif
