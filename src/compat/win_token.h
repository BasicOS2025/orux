/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_TOKEN_H
#define ORUX_WIN_TOKEN_H
#include "win_security.h"
#include <stdbool.h>

unsigned win_token_import(const char *name);
unsigned win_token_arity(unsigned id);
uint64_t win_token_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
bool win_token_close(uint64_t handle);
void win_token_reset(void);
unsigned win_token_park_thread(void);
void win_token_restore_thread(unsigned token);

unsigned win_token_handle_count(void);
#endif
