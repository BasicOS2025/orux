/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_IOCP_H
#define ORUX_WIN_IOCP_H
#include "win_security.h"
#include <stdbool.h>

enum { WIN_IOCP_MAX_ARGS=5 };
unsigned win_iocp_import(const char *name);
unsigned win_iocp_arity(unsigned id);
uint64_t win_iocp_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
bool win_iocp_reserve(uint64_t port,uint64_t key,uint64_t overlap,unsigned *ticket);
void win_iocp_finish(uint64_t port,unsigned ticket,unsigned error,unsigned bytes,bool deliver);
bool win_iocp_close(uint64_t handle);
bool win_iocp_valid(uint64_t handle);
void win_iocp_reset(void);
unsigned win_iocp_handle_count(void);
#endif
