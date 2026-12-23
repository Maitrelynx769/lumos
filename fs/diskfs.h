#ifndef LUMOS_DISKFS_H
#define LUMOS_DISKFS_H

#include <stddef.h>
#include <stdint.h>

#define DISKFS_MAX_FILE_SIZE 2048
#define DISKFS_MAX_NAME 11
#define DISKFS_VERSION_V3 3
#define DISKFS_FSCK_ERROR (-1)
#define DISKFS_FSCK_OK 0
#define DISKFS_FSCK_ERRORS 1
#define DISKFS_FSCK_REPAIRED 2

int diskfs_init(void);
int diskfs_init_nvme(void);
int diskfs_format(void);
int diskfs_format_v3(void);
int diskfs_version(void);
int diskfs_save_file(const char *name, const void *data, size_t size);
int diskfs_delete_file(const char *name);
int diskfs_make_directory(const char *path);
int diskfs_remove_directory(const char *path);
int diskfs_set_mode(const char *path, uint16_t mode);
int diskfs_fsck(int repair);
int diskfs_is_active(void);
int diskfs_is_read_only(void);

#endif
