/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_EXEC_REUSE_H
#define BASICOS_EXEC_REUSE_H
#include <stddef.h>
/* The old private COW arena may exceed the remaining alias window. The
 * prefix alone can be reused after complete old-range pin checks; the
 * caller must retire the unused tail after a successful replacement. */
static inline size_t elf_exec_reuse_capacity(size_t old_bytes,size_t shared,size_t window,size_t minimum){
    if(!shared||shared>=window||old_bytes<minimum)return 0;
    size_t cap=window-shared;
    if(cap>old_bytes)cap=old_bytes;
    cap&=~(size_t)4095;
    return cap>=minimum?cap:0;
}
#endif
