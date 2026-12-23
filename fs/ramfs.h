#ifndef LUMOS_RAMFS_H
#define LUMOS_RAMFS_H

#include <stddef.h>
#include <stdint.h>

#define RAMFS_PERMISSION_DENIED (-2)
#define RAMFS_NAME_MAX 32
#define RAMFS_PATH_MAX 128

struct ramfs_file_info {
    const char *name;
    const char *path;
    const uint8_t *data;
    size_t size;
    uint32_t owner_uid;
    uint32_t owner_gid;
    uint16_t mode;
    int is_directory;
};

int ramfs_init(void);
int ramfs_write_file(const char *path, const void *data, size_t size);
int ramfs_import_file(const char *path, const void *data, size_t size,
                      uint32_t owner_uid, uint32_t owner_gid, uint16_t mode);
int ramfs_import_directory(const char *path, uint32_t owner_uid, uint32_t owner_gid,
                           uint16_t mode);
int ramfs_import_root_mode(uint16_t mode);
int ramfs_remove_file(const char *path);
int ramfs_remove_directory(const char *path);
int ramfs_make_directory(const char *path);
int ramfs_change_directory(const char *path);
const char *ramfs_current_directory(void);
int ramfs_set_mode(const char *path, uint16_t mode);
void ramfs_clear(void);
int ramfs_read_file(const char *path, struct ramfs_file_info *info);
int ramfs_list_count(const char *path, size_t *count);
int ramfs_list_get(const char *path, size_t index, struct ramfs_file_info *info);
int ramfs_root_file_name(const char *path, char *name, size_t size);
int ramfs_canonical_path(const char *path, char *output, size_t size);
size_t ramfs_file_count(void);
int ramfs_get_file(size_t index, struct ramfs_file_info *info);
int ramfs_self_test(void);

#endif
