/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_NATIVE_BYTES_H
#define BASICOS_NATIVE_BYTES_H
#include <stddef.h>
#include <stdint.h>

/* Ordinary kernel RAM and mapped framebuffer accesses are synchronous.
 * x86 REP string operations preserve the forward byte-copy semantics,
 * handle unaligned addresses and avoid a per-byte branch for large copies.
 * DF is explicitly cleared; no SIMD or FPU state is touched. */
static inline void *native_copy_bytes(void *dst,const void *src,size_t n){
    uint8_t *out=dst;const uint8_t *in=src;
#if defined(__x86_64__) || defined(__i386__)
    if(n>=32){
        __asm__ volatile("cld; rep movsb" : "+D"(out),"+S"(in),"+c"(n) :: "memory","cc");
        return dst;
    }
#endif
    for(size_t i=0;i<n;i++)out[i]=in[i];
    return dst;
}
static inline void *native_fill_bytes(void *dst,int value,size_t n){
    uint8_t *out=dst;uint8_t byte=(uint8_t)value;
#if defined(__x86_64__) || defined(__i386__)
    if(n>=32){
        __asm__ volatile("cld; rep stosb" : "+D"(out),"+c"(n) : "a"(byte) : "memory","cc");
        return dst;
    }
#endif
    for(size_t i=0;i<n;i++)out[i]=byte;
    return dst;
}
/* Wide native string instructions are especially useful when the CPU
 * emulates REP byte-by-byte.  They preserve the exact forward semantics,
 * including unaligned and left-overlapping ranges.  Do not use SIMD. */
#ifdef __x86_64__
static inline void *native_copy_wide(void *dst,const void *src,size_t n){
    uint8_t *out=dst;const uint8_t *in=src;
    size_t words=n/8,tail=n%8;
    __asm__ volatile("cld; rep movsq" : "+D"(out),"+S"(in),"+c"(words) :: "memory","cc");
    __asm__ volatile("rep movsb" : "+D"(out),"+S"(in),"+c"(tail) :: "memory","cc");
    return dst;
}
static inline void *native_fill_wide(void *dst,int value,size_t n){
    uint8_t *out=dst;uint8_t byte=(uint8_t)value;
    size_t words=n/8,tail=n%8;
    uint64_t pattern=(uint64_t)byte*UINT64_C(0x0101010101010101);
    __asm__ volatile("cld; rep stosq" : "+D"(out),"+c"(words) : "a"(pattern) : "memory","cc");
    __asm__ volatile("rep stosb" : "+D"(out),"+c"(tail) : "a"(byte) : "memory","cc");
    return dst;
}
/* Require over 25% lower elapsed ticks before switching, not merely timing noise. */
static inline int native_wide_faster(uint64_t byte_ticks,uint64_t wide_ticks){
    return byte_ticks&&wide_ticks&&wide_ticks<byte_ticks-byte_ticks/4;
}
#endif
#endif
