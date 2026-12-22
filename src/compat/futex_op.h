/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_FUTEX_OP_H
#define ORUX_FUTEX_OP_H
#include <stdint.h>
#include <stdbool.h>
/* Linux FUTEX_WAKE_OP encoding. The caller commits the new word and wakes
 * waiters atomically with respect to its scheduler. */
static inline int32_t orux_sign12(uint32_t x) {
    return (int32_t)(x&0x7ff)-(int32_t)(x&0x800);
}
static inline int orux_futex_op(uint32_t encoded,uint32_t old,uint32_t *updated,bool *compare) {
    unsigned op=(encoded>>28)&15,cmp=(encoded>>24)&15;
    int32_t arg=orux_sign12(encoded>>12),cmp_arg=orux_sign12(encoded);
    uint32_t operand=(uint32_t)arg;
    if(op&8) {
        if(arg<0||arg>=32)return -22;
        operand=UINT32_C(1)<<arg;
        op&=7;
    }
    uint32_t value;
    switch(op) {
    case 0:value=operand;break;
    case 1:value=old+operand;break;
    case 2:value=old|operand;break;
    case 3:value=old&~operand;break;
    case 4:value=old^operand;break;
    default:return -38;
    }
    bool condition;
    int32_t lhs=(int32_t)old;
    switch(cmp) {
    case 0:condition=lhs==cmp_arg;break;
    case 1:condition=lhs!=cmp_arg;break;
    case 2:condition=lhs<cmp_arg;break;
    case 3:condition=lhs<=cmp_arg;break;
    case 4:condition=lhs>cmp_arg;break;
    case 5:condition=lhs>=cmp_arg;break;
    default:return -38;
    }
    *updated=value;*compare=condition;return 0;
}
#endif
