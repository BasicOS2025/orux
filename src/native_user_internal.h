/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASICOS_NATIVE_USER_INTERNAL_H
#define BASICOS_NATIVE_USER_INTERNAL_H
#include <stdint.h>
#include <stddef.h>
/* Internal, only for the digest-pinned diagnostic fixture. No user-supplied
   entry point or syscall handler is exposed by this interface. */
typedef long (*native_fixture_dispatch_fn)(uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t,uint64_t);
long native_user_fixture_run(uint64_t *,uint64_t,uint64_t,native_fixture_dispatch_fn);
void *native_fixture_allocate(size_t);
void native_fixture_release(void *,size_t);
#endif
