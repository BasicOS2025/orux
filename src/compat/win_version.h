/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_VERSION_H
#define ORUX_WIN_VERSION_H
#include "win_security.h"
unsigned win_version_import(const char *name);
unsigned win_version_arity(unsigned id);
uint64_t win_version_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
#endif
