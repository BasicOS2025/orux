/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_NLS_H
#define ORUX_WIN_NLS_H
#include "win_security.h"
void *win_nls_storage_allocate(size_t bytes);
void win_nls_storage_release(void *data,size_t bytes);
uint64_t win_compare_string(const struct win_guest *guest,const uint64_t *args,bool ordinal,uint32_t *error);
bool win_nls_upper(uint16_t *unit);
uint16_t win_ansi_decode(uint8_t byte);
uint8_t win_ansi_encode(uint16_t unit);
unsigned win_cp_info(const struct win_guest *,unsigned,uint64_t,uint32_t *);
unsigned win_convert_text(const struct win_guest *,const uint64_t *,bool,uint32_t *);
void win_print_wide(const uint8_t *,unsigned);
unsigned win_calendar(const struct win_guest *,const uint64_t *,bool,bool,const uint16_t *,uint32_t *);
unsigned win_classify(const struct win_guest *,const uint64_t *,bool,uint32_t *);
int win_lstrcmpi(const struct win_guest *,const uint64_t *,bool,uint32_t *);
#endif
