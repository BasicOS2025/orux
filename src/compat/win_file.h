/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_WIN_FILE_H
#define ORUX_WIN_FILE_H
#include "win_security.h"
#include "guest_disk.h"
#include <stdbool.h>

enum { WIN_FILE_MAX_ARGS=6 };
unsigned win_file_import(const char *name);
unsigned win_file_arity(unsigned id,unsigned word);
uint64_t win_file_call(unsigned id,const struct win_guest *guest,const uint64_t *args,uint32_t *error);
uint64_t win_file_open(const struct win_guest *guest,const uint64_t *args,uint32_t *error);
uint64_t win_file_module_name(const struct win_guest *guest,const char *name,uint64_t buffer,unsigned units,uint32_t *error);
bool win_file_read(const struct win_guest *guest,const uint64_t *args,uint64_t *value,uint32_t *error);
bool win_file_valid(uint64_t handle);
bool win_file_close(uint64_t handle);
struct exfat_node;
bool win_file_mapping_source(uint64_t handle,struct exfat_node *node,const char **path);
void win_file_refresh(void);
void win_file_clear_locks(void);
void win_file_reset(void);
unsigned win_file_resolve(const struct win_guest *guest,uint64_t address,unsigned units,char path[GUEST_PATH_MAX]);
const char *win_file_cwd(void);
void win_file_child_paths(const char *directory,const char *image_directory);
bool win_file_default_command(const char *name,uint16_t *line,unsigned units);
unsigned win_file_prepare_inheritance(const struct win_guest *guest,bool enabled,uint64_t list,size_t size);
void win_file_commit_inheritance(void);
void win_file_apply_inheritance(void);
void win_file_finish_inheritance(void);
unsigned win_file_handle_count(void);
unsigned win_mapped_name(const struct win_guest *,const char *,bool,uint64_t,unsigned,uint32_t *);
#endif
