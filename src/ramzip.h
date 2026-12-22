/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_RAMZIP_H
#define ORUX_RAMZIP_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { RAMZIP_PAGE=4096, RAMZIP_PAGES=256, RAMZIP_SIZE=RAMZIP_PAGE*RAMZIP_PAGES,
       RAMZIP_POOL=256*1024 };
/* Sparse, compressed native RAM block store. No backing disk and no automatic swap. */
size_t ramzip_read(uint32_t offset, void *data, size_t length);
size_t ramzip_write(uint32_t offset, const void *data, size_t length);
void ramzip_info(unsigned *pages, unsigned *bytes);
bool ramzip_selftest(void);
#endif
