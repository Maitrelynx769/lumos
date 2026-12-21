#ifndef LUMOS_RAMFS_H
#define LUMOS_RAMFS_H

#include <stddef.h>
#include <stdint.h>

#define RAMFS_PERMISSION_DENIED (-2)

struct ramfs_file_info {
    const char *name;
    const uint8_t *data;
    size_t size;
    uint32_t owner_uid;
    uint32_t owner_gid;
    uint16_t mode;
};

int ramfs_init(void);
int ramfs_write_file(const char *path, const void *data, size_t size);
int ramfs_import_file(const char *path, const void *data, size_t size,
                      uint32_t owner_uid, uint32_t owner_gid, uint16_t mode);
int ramfs_remove_file(const char *path);
int ramfs_set_mode(const char *path, uint16_t mode);
void ramfs_clear(void);
int ramfs_read_file(const char *path, struct ramfs_file_info *info);
size_t ramfs_file_count(void);
int ramfs_get_file(size_t index, struct ramfs_file_info *info);
int ramfs_self_test(void);

#endif
