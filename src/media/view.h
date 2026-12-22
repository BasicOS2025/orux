/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASIC_VIEW_H
#define BASIC_VIEW_H
#include "os.h"
typedef bool (*media_reader)(unsigned,size_t,void *,size_t);
bool media_open(media_reader read,unsigned index,size_t length);
bool media_tick(void);
bool media_video(void);
void media_toggle(void);
void media_close(void);
void media_draw(uint32_t *canvas,unsigned pitch,unsigned width,unsigned height);
const char *media_type(const char *name);
#endif
