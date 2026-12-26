/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef BASIC_NTFS_H
#define BASIC_NTFS_H
#include "storage.h"
struct ntfs_file {
    uint64_t mount_generation;
    uint32_t number;
    uint16_t sequence;
    uint64_t length;
    bool directory;
    char name[256];
};
void ntfs_unmount(void);
bool ntfs_mount(const struct block_device *disk,uint64_t start,uint64_t sectors);
bool ntfs_next(uint32_t parent,uint32_t *cursor,struct ntfs_file *file);
bool ntfs_read(const struct ntfs_file *file,size_t offset,void *out,size_t length);
bool ntfs_replace(const struct ntfs_file *file,const void *data,size_t length);
#endif
