/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_SYNC_H
#define ORUX_WIN_SYNC_H
#include "win_security.h"
#include <stdbool.h>

enum { WIN_SYNC_MAX_ARGS=7 };
unsigned win_sync_import(const char *name);
unsigned win_sync_arity(unsigned id);
uint32_t win_sync_peek(const struct win_guest *,uint64_t,uint32_t *);
bool win_sync_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint64_t *value,uint32_t *error);
bool win_sync_close(uint64_t handle);
unsigned win_sync_event_acquire(uint64_t handle);
void win_sync_event_complete(unsigned reference);
void win_sync_reset(void);
void win_sync_thread_exit(uint32_t tid);
unsigned win_sync_handle_count(void);
bool win_sync_srw(const struct win_guest *,uint64_t,bool,bool);
const char *win_sync_type(uint64_t,unsigned *,unsigned *);
#endif
