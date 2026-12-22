/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WINE_STRING_H
#define ORUX_WINE_STRING_H

#include <stddef.h>

const void *wine_memchr(const void *ptr,int value,size_t count);
int wine_memcmp(const void *first,const void *second,size_t count);
void *wine_memmove(void *dst,const void *src,size_t count);
int wine_strcmp(const char *first,const char *second);
int wine_strncmp(const char *first,const char *second,size_t count);
size_t wine_strnlen(const char *text,size_t count);

#endif
