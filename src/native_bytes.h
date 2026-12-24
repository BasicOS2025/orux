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
#endif
