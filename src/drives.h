/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASIC_DRIVES_H
#define BASIC_DRIVES_H
#include "storage.h"
struct drive_item { char name[256]; uint64_t length; bool directory; };
bool drive_open(unsigned index);
const char *drive_type(void);
const struct drive_item *drive_at(unsigned index);
bool drive_enter(unsigned index);
bool drive_up(void);
bool drive_read(unsigned index,size_t offset,void *out,size_t size);
bool drive_replace(unsigned index,const void *data,size_t size);
#endif
