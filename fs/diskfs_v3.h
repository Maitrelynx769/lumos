#ifndef LUMOS_DISKFS_V3_H
#define LUMOS_DISKFS_V3_H

#include <stddef.h>
#include <stdint.h>

int diskfs_v3_format(void);
int diskfs_v3_init(void);
void diskfs_v3_reset(void);
int diskfs_v3_invalidate(void);
int diskfs_v3_probe(void);
int diskfs_v3_is_active(void);
int diskfs_v3_save_file(const char *path, const void *data, size_t size);
int diskfs_v3_delete_file(const char *path);
int diskfs_v3_make_directory(const char *path);
int diskfs_v3_remove_directory(const char *path);
int diskfs_v3_set_mode(const char *path, uint16_t mode);
int diskfs_v3_fsck(int repair);

#endif
