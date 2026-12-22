/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_ATTR_H
#define ORUX_WIN_ATTR_H
#include "win_security.h"

enum { WIN_ATTR_MAX_ARGS=7 };
struct win_start_attributes {
    uint64_t handles;
    size_t handles_size;
};
unsigned win_attr_import(const char *name);
unsigned win_attr_arity(unsigned id);
uint64_t win_attr_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
uint32_t win_attr_startup(const struct win_guest *guest,uint64_t address,struct win_start_attributes *out);
#endif
