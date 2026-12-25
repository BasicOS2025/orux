/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_EXFAT_H
#define ORUX_EXFAT_H
#include "storage.h"

struct exfat_node {
    uint32_t cluster;
    uint64_t length, valid;
    bool directory, contiguous;
    uint64_t entry;
    unsigned entries;
    uint16_t attributes;
    uint64_t created,modified,accessed;
};
typedef bool (*exfat_reader)(uint64_t sector,uint8_t *out);
typedef bool (*exfat_bulk_reader)(uint64_t sector,uint8_t *out,unsigned count);
void exfat_set_bulk_reader(exfat_bulk_reader reader);
typedef bool (*exfat_writer_sector)(uint64_t sector,const uint8_t *out);
uint32_t exfat_serial(void);
uint32_t exfat_cluster_bytes(void);
const struct exfat_node *exfat_root(void);
void exfat_external(bool external);
bool exfat_mount(uint32_t start,uint32_t length,exfat_reader read,exfat_writer_sector write,struct exfat_node *apps);
struct exfat_writer {
    uint32_t first, last;
    unsigned sectors, buffered;
    uint64_t bytes;
    uint8_t tail[DISK_SECTOR];
};
bool exfat_find(const struct exfat_node *dir,const char *name,struct exfat_node *found);
bool exfat_find_path(const char *path,struct exfat_node *found);
bool exfat_append(struct exfat_writer *writer,const void *data,size_t bytes);
bool exfat_finish(struct exfat_writer *writer,struct exfat_node *node);
void exfat_abort(const struct exfat_writer *writer);
bool exfat_attributes(const struct exfat_node *dir,const struct exfat_node *node,unsigned attrs);
bool exfat_reserve_directory_entry(const struct exfat_node *parent,struct exfat_node *dir,const char *name);
bool exfat_publish_from(const struct exfat_node *from,const struct exfat_node *dir,const char *name,
                        const struct exfat_node *node,struct exfat_node *created);
bool exfat_publish(const struct exfat_node *dir,const char *name,const struct exfat_node *node,struct exfat_node *created);
bool exfat_unlink(const struct exfat_node *dir,const struct exfat_node *node);
void exfat_release(const struct exfat_node *node);
bool exfat_mkdir(const struct exfat_node *dir,const char *name,struct exfat_node *created);
bool exfat_empty(const struct exfat_node *node);
bool exfat_duplicate(const struct exfat_node *source,struct exfat_writer *writer);
bool exfat_read(const struct exfat_node *node,uint64_t offset,void *buffer,size_t bytes);
bool exfat_entry(const struct exfat_node *dir,uint64_t *cursor,struct exfat_node *node,char name[64]);
bool exfat_space(uint32_t *bytes,uint32_t *total,uint32_t *available);
#endif
