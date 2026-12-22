/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_SECURITY_H
#define ORUX_WIN_SECURITY_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

struct win_guest {
    void *context;
    uint8_t *(*memory)(void *context,uint64_t address,size_t bytes);
    unsigned word;
    const uint8_t *(*read)(void *context,uint64_t address,size_t bytes);
    uint32_t pid,tid;
    bool (*waitable)(void *context,uint64_t handle,bool *ready);
};
static inline const uint8_t *win_guest_input(const struct win_guest *guest,uint64_t address,size_t bytes) {
    return address?guest->read(guest->context,address,bytes):NULL;
}

unsigned win_security_import(const char *name);
unsigned win_security_arity(unsigned id);
uint64_t win_security_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *last_error);
void win_security_reset(void);

unsigned win_security_handle_count(void);
enum nt_registry_op { NT_CREATE, NT_OPEN, NT_DELETE, NT_SET, NT_QUERY };
uint32_t win_nt_registry(enum nt_registry_op,const struct win_guest *,const uint64_t *);
bool win_key_close(uint64_t);
bool win_key_valid(uint64_t);
#endif
