/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_SERVICE_H
#define ORUX_WIN_SERVICE_H
#include "win_security.h"

enum { WIN_SERVICE_MAX_ARGS=13 };
unsigned win_service_import(const char *name);
unsigned win_service_arity(unsigned id);
uint64_t win_service_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
void win_service_reset(void);
#endif
