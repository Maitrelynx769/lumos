#include "ramfs.h"
#include "../kernel/accounts.h"
#include "../kernel/heap.h"
#include "../kernel/libc.h"

#define RAMFS_MAX_FILES 16
#define RAMFS_NAME_MAX 32
#define RAMFS_DEFAULT_MODE 0644

struct ramfs_file {
    int used;
    char name[RAMFS_NAME_MAX];
    uint8_t *data;
    size_t size;
    uint32_t owner_uid;
    uint32_t owner_gid;
    uint16_t mode;
};

static struct ramfs_file files[RAMFS_MAX_FILES];
static int initialized;

static int normalize_path(const char *path, char *name) {
    if (path == 0) {
        return -1;
    }
    while (*path == '/') {
        ++path;
    }
    if (*path == '\0') {
        return -1;
    }
    size_t length = 0;
    while (*path != '\0') {
        if (*path == '/' || length + 1 >= RAMFS_NAME_MAX) {
            return -1;
        }
        name[length++] = *path++;
    }
    if (length == 0 || (length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.')) {
        return -1;
    }
    name[length] = '\0';
    return 0;
}

static struct ramfs_file *find_file(const char *name) {
    for (size_t index = 0; index < RAMFS_MAX_FILES; ++index) {
        if (files[index].used && strcmp(files[index].name, name) == 0) {
            return &files[index];
        }
    }
    return 0;
}

static int write_file(const char *name, const void *data, size_t size, int import,
                      uint32_t owner_uid, uint32_t owner_gid, uint16_t mode) {
    if ((size > 0 && data == 0) || mode > 0777) {
        return -1;
    }
    struct ramfs_file *file = find_file(name);
    if (file != 0 && !import &&
        accounts_check_permission(file->owner_uid, file->owner_gid, file->mode,
                                  ACCOUNT_PERMISSION_WRITE) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    size_t free_index = RAMFS_MAX_FILES;
    if (file == 0) {
        for (size_t index = 0; index < RAMFS_MAX_FILES; ++index) {
            if (!files[index].used) {
                free_index = index;
                break;
            }
        }
        if (free_index == RAMFS_MAX_FILES) {
            return -1;
        }
    }
    uint8_t *copy = 0;
    if (size > 0) {
        copy = kmalloc(size);
        if (copy == 0) {
            return -1;
        }
        memcpy(copy, data, size);
    }
    if (file != 0) {
        uint8_t *old_data = file->data;
        file->data = copy;
        file->size = size;
        if (import) {
            file->owner_uid = owner_uid;
            file->owner_gid = owner_gid;
            file->mode = mode;
        }
        if (old_data != 0) {
            kfree(old_data);
        }
        return 0;
    }
    file = &files[free_index];
    memset(file, 0, sizeof(*file));
    file->used = 1;
    memcpy(file->name, name, strlen(name) + 1);
    file->data = copy;
    file->size = size;
    if (import) {
        file->owner_uid = owner_uid;
        file->owner_gid = owner_gid;
        file->mode = mode;
    } else {
        file->owner_uid = accounts_current_uid();
        file->owner_gid = accounts_current_gid();
        file->mode = RAMFS_DEFAULT_MODE;
    }
    return 0;
}

static void fill_info(struct ramfs_file *file, struct ramfs_file_info *info) {
    info->name = file->name;
    info->data = file->data;
    info->size = file->size;
    info->owner_uid = file->owner_uid;
    info->owner_gid = file->owner_gid;
    info->mode = file->mode;
}

int ramfs_init(void) {
    static const char hello[] = "Hello from Lumos!\n";
    static const char readme[] = "Lumos RAMFS\nhelp ls cat echo ps meminfo clear\n";
    static const char motd[] = "Step 3: shell and RAMFS\n";
    memset(files, 0, sizeof(files));
    initialized = 0;
    if (write_file("hello.txt", hello, sizeof(hello) - 1, 1, 0, 0, 0444) != 0 ||
        write_file("readme.txt", readme, sizeof(readme) - 1, 1, 0, 0, 0444) != 0 ||
        write_file("motd.txt", motd, sizeof(motd) - 1, 1, 0, 0, 0444) != 0) {
        return -1;
    }
    initialized = 1;
    return 0;
}

int ramfs_write_file(const char *path, const void *data, size_t size) {
    char name[RAMFS_NAME_MAX];
    if (!initialized || normalize_path(path, name) != 0) {
        return -1;
    }
    return write_file(name, data, size, 0, 0, 0, RAMFS_DEFAULT_MODE);
}

int ramfs_import_file(const char *path, const void *data, size_t size,
                      uint32_t owner_uid, uint32_t owner_gid, uint16_t mode) {
    char name[RAMFS_NAME_MAX];
    if (!initialized || normalize_path(path, name) != 0) {
        return -1;
    }
    return write_file(name, data, size, 1, owner_uid, owner_gid, mode);
}

int ramfs_remove_file(const char *path) {
    char name[RAMFS_NAME_MAX];
    if (!initialized || normalize_path(path, name) != 0) {
        return -1;
    }
    struct ramfs_file *file = find_file(name);
    if (file == 0) {
        return -1;
    }
    if (accounts_check_permission(file->owner_uid, file->owner_gid, file->mode,
                                  ACCOUNT_PERMISSION_WRITE) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    if (file->data != 0) {
        kfree(file->data);
    }
    memset(file, 0, sizeof(*file));
    return 0;
}

int ramfs_set_mode(const char *path, uint16_t mode) {
    char name[RAMFS_NAME_MAX];
    if (!initialized || normalize_path(path, name) != 0 || mode > 0777) {
        return -1;
    }
    struct ramfs_file *file = find_file(name);
    if (file == 0) {
        return -1;
    }
    if (accounts_current_uid() != 0 && accounts_current_uid() != file->owner_uid) {
        return RAMFS_PERMISSION_DENIED;
    }
    file->mode = mode;
    return 0;
}

void ramfs_clear(void) {
    if (!initialized) {
        return;
    }
    for (size_t index = 0; index < RAMFS_MAX_FILES; ++index) {
        if (files[index].data != 0) {
            kfree(files[index].data);
        }
    }
    memset(files, 0, sizeof(files));
}

int ramfs_read_file(const char *path, struct ramfs_file_info *info) {
    char name[RAMFS_NAME_MAX];
    if (!initialized || info == 0 || normalize_path(path, name) != 0) {
        return -1;
    }
    struct ramfs_file *file = find_file(name);
    if (file == 0) {
        return -1;
    }
    if (accounts_check_permission(file->owner_uid, file->owner_gid, file->mode,
                                  ACCOUNT_PERMISSION_READ) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    fill_info(file, info);
    return 0;
}

size_t ramfs_file_count(void) {
    if (!initialized) {
        return 0;
    }
    size_t count = 0;
    for (size_t index = 0; index < RAMFS_MAX_FILES; ++index) {
        if (files[index].used) {
            ++count;
        }
    }
    return count;
}

int ramfs_get_file(size_t index, struct ramfs_file_info *info) {
    if (!initialized || info == 0) {
        return -1;
    }
    for (size_t file_index = 0; file_index < RAMFS_MAX_FILES; ++file_index) {
        if (!files[file_index].used) {
            continue;
        }
        if (index == 0) {
            fill_info(&files[file_index], info);
            if (accounts_check_permission(files[file_index].owner_uid, files[file_index].owner_gid,
                                          files[file_index].mode, ACCOUNT_PERMISSION_READ) != 0) {
                info->data = 0;
            }
            return 0;
        }
        --index;
    }
    return -1;
}

static int bytes_equal(const uint8_t *data, const char *expected, size_t size) {
    for (size_t index = 0; index < size; ++index) {
        if (data[index] != (uint8_t)expected[index]) {
            return 0;
        }
    }
    return 1;
}

int ramfs_self_test(void) {
    static const char first[] = "first";
    static const char second[] = "second";
    struct ramfs_file_info info;
    if (!initialized ||
        ramfs_write_file("selftest.tmp", first, sizeof(first) - 1) != 0 ||
        ramfs_read_file("/selftest.tmp", &info) != 0 ||
        info.size != sizeof(first) - 1 || !bytes_equal(info.data, first, info.size) ||
        info.owner_uid != accounts_current_uid() || info.owner_gid != accounts_current_gid() ||
        info.mode != RAMFS_DEFAULT_MODE ||
        ramfs_write_file("selftest.tmp", second, sizeof(second) - 1) != 0 ||
        ramfs_read_file("selftest.tmp", &info) != 0 ||
        info.size != sizeof(second) - 1 || !bytes_equal(info.data, second, info.size) ||
        info.owner_uid != accounts_current_uid() || info.mode != RAMFS_DEFAULT_MODE ||
        ramfs_remove_file("selftest.tmp") != 0 ||
        ramfs_read_file("selftest.tmp", &info) == 0) {
        return -1;
    }
    return 0;
}
