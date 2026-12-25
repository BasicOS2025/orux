/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_GUEST_DISK_H
#define ORUX_GUEST_DISK_H
#include "exfat.h"

enum guest_disk_result {
    GUEST_DISK_OK, GUEST_DISK_UNAVAILABLE, GUEST_DISK_BAD_PATH, GUEST_DISK_MISSING_PARENT,
    GUEST_DISK_MISSING, GUEST_DISK_EXISTS, GUEST_DISK_IO, GUEST_DISK_DENIED,
    GUEST_DISK_NOT_EMPTY, GUEST_DISK_BUSY, GUEST_DISK_NOT_DIRECTORY
};
enum { GUEST_PATH_MAX=768 };
bool disk_system_file(const char *path,struct exfat_node *node);
bool disk_ensure_machine_id(void);
bool disk_system_stat(const char *path,struct exfat_node *node);
enum guest_disk_result disk_system_mkdir(const char *path);
enum guest_disk_result disk_system_rmdir(const char *path,uint32_t expected_cluster);
bool disk_guest_cwd(char *path,size_t size);
enum guest_disk_result disk_guest_stat(const char *path,struct exfat_node *node,uint32_t *parent_cluster);
enum guest_disk_result disk_guest_mkdir(const char *path);
enum guest_disk_result disk_guest_remove(const char *path,bool directory);
enum guest_disk_result disk_guest_attributes(const char *path,unsigned attrs);
enum guest_disk_result disk_guest_move(const char *path,const char *target);
#endif
