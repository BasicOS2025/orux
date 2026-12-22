/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_PIPE_H
#define ORUX_WIN_PIPE_H
#include "win_security.h"
#include <stdbool.h>

enum { WIN_PIPE_MAX_ARGS=8 };
unsigned win_pipe_import(const char *name);
unsigned win_pipe_arity(unsigned id);
uint64_t win_pipe_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
bool win_pipe_name(const struct win_guest *guest,uint64_t address,bool wide);
bool win_pipe_handle(uint64_t handle);
bool win_pipe_associate_port(uint64_t handle,uint64_t port,uint64_t key,uint32_t *error);
bool win_pipe_notification_modes(uint64_t handle,unsigned flags,uint32_t *error);
uint64_t win_pipe_open(const struct win_guest *guest,const uint64_t *args,bool wide,uint32_t *error);
bool win_pipe_write(const struct win_guest *guest,const uint64_t *args,uint64_t *value,uint32_t *error);
uint64_t win_pipe_read(const struct win_guest *guest,const uint64_t *args,uint32_t *error);
bool win_pipe_close(const struct win_guest *guest,uint64_t handle);
void win_pipe_reset(void);
unsigned win_pipe_handle_count(void);
#endif
