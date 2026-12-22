/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_JOB_H
#define ORUX_WIN_JOB_H
#include "win_security.h"
#include <stdbool.h>

enum { WIN_JOB_MAX_ARGS=5 };
struct win_job_exit { bool requested; uint32_t code; };
unsigned win_job_import(const char *name);
unsigned win_job_arity(unsigned id);
uint64_t win_job_call(unsigned id,const struct win_guest *guest,const uint64_t *args,
                      uint32_t *error,struct win_job_exit *exit);
bool win_job_close(uint64_t handle,struct win_job_exit *exit);
unsigned win_job_waitable(uint64_t handle,bool *ready,uint32_t *error);
void win_job_reset(void);
unsigned win_job_handle_count(void);
#endif
