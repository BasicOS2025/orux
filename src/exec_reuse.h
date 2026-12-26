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
/* Bounded constrained LXQt browser admission. V160 reached
 * a real Chrome frame with 1408 MiB reserved and 587808 KiB remaining
 * within the live browser's low arena, while the next isolated renderer
 * needed about 81 MiB but the supervisor had only 84 MiB left.
 * In the real V165 integrated guest, together with the nested COW
 * headroom policy, the 1344 MiB browser rendered its first window and
 * the next isolated 81 MiB renderer succeeded with 148 MiB root free
 * and the existing 64 MiB reserve. V168's page start consumed another
 * 81 MiB renderer and failed the following fork at 66 MiB root free.
 * The main browser still had over 500 MiB free in the 1344 MiB run;
 * return 192 MiB of that margin for additional isolated renderers.
 * Wider budgets stay unchanged. */
static inline size_t elf_browser_start_budget(int integrated,size_t room,size_t high){
    const size_t limit=(size_t)3<<30;
    if(!integrated)return (size_t)1536<<20;
    const int constrained=room<limit&&high<limit-room;
    return (size_t)(constrained?1152u:1472u)<<20;
}
#endif
