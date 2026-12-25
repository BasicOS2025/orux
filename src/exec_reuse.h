/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_EXEC_REUSE_H
#define BASICOS_EXEC_REUSE_H
#include <stddef.h>
#include <stdint.h>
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
/* The equal-split target is only a preference, not an admission limit.
 * If the complete page-aligned minimum fits in physically unassigned
 * low RAM, keep the root reserve and admit that minimum instead of
 * falsely returning ENOMEM because there are many unused PID slots. */
static inline size_t elf_exec_low_capacity(size_t preferred,size_t room,size_t reserve,size_t minimum){
    if(room<=reserve||minimum>SIZE_MAX-4095u)return 0;
    const size_t available=(room-reserve)&~(size_t)4095;
    const size_t floor=(minimum+4095u)&~(size_t)4095;
    if(floor>available)return preferred<available?(preferred&~(size_t)4095):available;
    preferred&=~(size_t)4095;
    if(preferred<floor)preferred=floor;
    return preferred<available?preferred:available;
}
#endif
