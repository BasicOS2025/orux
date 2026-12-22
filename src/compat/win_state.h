/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_STATE_H
#define ORUX_WIN_STATE_H

/* Mutable compatibility state scoped to one concurrently live guest address space. */
#define WIN_PROCESS_STATE __attribute__((section(".bss.win_process")))

#endif
