#include "ramfs.h"
#include "../kernel/accounts.h"
#include "../kernel/heap.h"
#include "../kernel/libc.h"

#define RAMFS_MAX_FILES 16
#define RAMFS_MAX_DIRS 16
#define RAMFS_MAX_ENTRIES (RAMFS_MAX_FILES + RAMFS_MAX_DIRS)
#define RAMFS_DEFAULT_FILE_MODE 0644
#define RAMFS_DEFAULT_DIR_MODE 0755
#define RAMFS_ROOT_MODE 0775
#define RAMFS_ROOT_GROUP 1000

struct ramfs_entry {
    int used;
    int is_directory;
    char name[RAMFS_NAME_MAX];
    char path[RAMFS_PATH_MAX];
    struct ramfs_entry *parent;
    uint8_t *data;
    size_t size;
    uint32_t owner_uid;
    uint32_t owner_gid;
    uint16_t mode;
};

static struct ramfs_entry entries[RAMFS_MAX_ENTRIES];
static struct ramfs_entry root_directory;
static struct ramfs_entry *current_directory;
static int initialized;

static void reset_root(void) {
    memset(&root_directory, 0, sizeof(root_directory));
    root_directory.used = 1;
    root_directory.is_directory = 1;
    root_directory.owner_uid = 0;
    root_directory.owner_gid = RAMFS_ROOT_GROUP;
    root_directory.mode = RAMFS_ROOT_MODE;
    root_directory.path[0] = '/';
    root_directory.path[1] = '\0';
    current_directory = &root_directory;
}

static struct ramfs_entry *find_child(struct ramfs_entry *parent, const char *name) {
    for (size_t index = 0; index < RAMFS_MAX_ENTRIES; ++index) {
        if (entries[index].used && entries[index].parent == parent &&
            strcmp(entries[index].name, name) == 0) {
            return &entries[index];
        }
    }
    return 0;
}

static size_t count_type(int is_directory) {
    size_t count = 0;
    for (size_t index = 0; index < RAMFS_MAX_ENTRIES; ++index) {
        if (entries[index].used && entries[index].is_directory == is_directory) {
            ++count;
        }
    }
    return count;
}

static struct ramfs_entry *allocate_entry(int is_directory) {
    size_t maximum = is_directory ? RAMFS_MAX_DIRS : RAMFS_MAX_FILES;
    if (count_type(is_directory) >= maximum) {
        return 0;
    }
    for (size_t index = 0; index < RAMFS_MAX_ENTRIES; ++index) {
        if (!entries[index].used) {
            return &entries[index];
        }
    }
    return 0;
}

static int make_entry_path(struct ramfs_entry *parent, const char *name, char *path) {
    size_t parent_length = strlen(parent->path);
    size_t name_length = strlen(name);
    int is_root = parent == &root_directory;
    size_t length = parent_length + (is_root ? 0 : 1) + name_length;
    if (length >= RAMFS_PATH_MAX) {
        return -1;
    }
    if (is_root) {
        path[0] = '/';
        memcpy(path + 1, name, name_length + 1);
    } else {
        memcpy(path, parent->path, parent_length);
        path[parent_length] = '/';
        memcpy(path + parent_length + 1, name, name_length + 1);
    }
    return 0;
}

static int copy_component(const char *start, size_t length, char *name) {
    if (length == 0 || length >= RAMFS_NAME_MAX) {
        return -1;
    }
    for (size_t index = 0; index < length; ++index) {
        uint8_t character = (uint8_t)start[index];
        if (character < 32 || character == 127 || character == '\\') {
            return -1;
        }
    }
    memcpy(name, start, length);
    name[length] = '\0';
    return 0;
}

static int resolve_path(const char *path, int allow_missing, int check_permissions,
                        struct ramfs_entry **entry, struct ramfs_entry **parent,
                        char *name, int *directory_only) {
    if (!initialized || path == 0 || *path == '\0' || entry == 0 || parent == 0 ||
        name == 0 || directory_only == 0) {
        return -1;
    }
    *entry = 0;
    *parent = 0;
    name[0] = '\0';
    *directory_only = 0;
    struct ramfs_entry *current = path[0] == '/' ? &root_directory : current_directory;
    const char *cursor = path;
    for (;;) {
        while (*cursor == '/') {
            ++cursor;
        }
        if (*cursor == '\0') {
            *entry = current;
            *parent = current->parent;
            *directory_only = 1;
            return 0;
        }
        if (!current->is_directory) {
            return -1;
        }
        if (check_permissions &&
            accounts_check_permission(current->owner_uid, current->owner_gid, current->mode,
                                      ACCOUNT_PERMISSION_EXEC) != 0) {
            return RAMFS_PERMISSION_DENIED;
        }
        const char *start = cursor;
        while (*cursor != '\0' && *cursor != '/') {
            ++cursor;
        }
        size_t length = (size_t)(cursor - start);
        const char *rest = cursor;
        while (*rest == '/') {
            ++rest;
        }
        int final = *rest == '\0';
        int trailing_slash = final && *cursor == '/';
        if (length == 1 && start[0] == '.') {
            if (final) {
                *entry = current;
                *parent = current->parent;
                *directory_only = 1;
                return 0;
            }
            continue;
        }
        if (length == 2 && start[0] == '.' && start[1] == '.') {
            if (current->parent != 0) {
                current = current->parent;
            }
            if (final) {
                *entry = current;
                *parent = current->parent;
                *directory_only = 1;
                return 0;
            }
            continue;
        }
        char component[RAMFS_NAME_MAX];
        if (copy_component(start, length, component) != 0) {
            return -1;
        }
        struct ramfs_entry *child = find_child(current, component);
        if (child == 0) {
            if (!final || !allow_missing) {
                return -1;
            }
            *parent = current;
            memcpy(name, component, length + 1);
            *directory_only = trailing_slash;
            return 0;
        }
        if (final) {
            if (trailing_slash && !child->is_directory) {
                return -1;
            }
            *entry = child;
            *parent = current;
            memcpy(name, component, length + 1);
            *directory_only = trailing_slash;
            return 0;
        }
        if (!child->is_directory) {
            return -1;
        }
        current = child;
    }
}

static int write_file_entry(struct ramfs_entry *parent, const char *name,
                            const void *data, size_t size, int import,
                            uint32_t owner_uid, uint32_t owner_gid, uint16_t mode) {
    if (parent == 0 || !parent->is_directory || (size > 0 && data == 0) || mode > 0777) {
        return -1;
    }
    struct ramfs_entry *file = find_child(parent, name);
    if (file != 0 && file->is_directory) {
        return -1;
    }
    if (file != 0 && !import &&
        accounts_check_permission(file->owner_uid, file->owner_gid, file->mode,
                                  ACCOUNT_PERMISSION_WRITE) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    struct ramfs_entry *new_entry = 0;
    char path[RAMFS_PATH_MAX];
    if (file == 0) {
        new_entry = allocate_entry(0);
        if (new_entry == 0 || make_entry_path(parent, name, path) != 0) {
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
    file = new_entry;
    memset(file, 0, sizeof(*file));
    file->used = 1;
    file->parent = parent;
    memcpy(file->name, name, strlen(name) + 1);
    memcpy(file->path, path, strlen(path) + 1);
    file->data = copy;
    file->size = size;
    if (import) {
        file->owner_uid = owner_uid;
        file->owner_gid = owner_gid;
        file->mode = mode;
    } else {
        file->owner_uid = accounts_current_uid();
        file->owner_gid = accounts_current_gid();
        file->mode = RAMFS_DEFAULT_FILE_MODE;
    }
    return 0;
}

static void fill_info(struct ramfs_entry *entry, struct ramfs_file_info *info) {
    info->name = entry->name;
    info->path = entry->path;
    info->data = entry->data;
    info->size = entry->size;
    info->owner_uid = entry->owner_uid;
    info->owner_gid = entry->owner_gid;
    info->mode = entry->mode;
    info->is_directory = entry->is_directory;
}

int ramfs_init(void) {
    static const char hello[] = "Hello from Lumos!\n";
    static const char readme[] = "Lumos RAMFS\nhelp ls cat echo ps meminfo clear\n";
    static const char motd[] = "Step 3: shell and RAMFS\n";
    if (initialized) {
        ramfs_clear();
    }
    memset(entries, 0, sizeof(entries));
    initialized = 0;
    reset_root();
    initialized = 1;
    if (write_file_entry(&root_directory, "hello.txt", hello, sizeof(hello) - 1, 1, 0, 0, 0444) != 0 ||
        write_file_entry(&root_directory, "readme.txt", readme, sizeof(readme) - 1, 1, 0, 0, 0444) != 0 ||
        write_file_entry(&root_directory, "motd.txt", motd, sizeof(motd) - 1, 1, 0, 0, 0444) != 0) {
        return -1;
    }
    return 0;
}

int ramfs_write_file(const char *path, const void *data, size_t size) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 1, 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    if (entry != 0) {
        if (entry->is_directory || directory_only) {
            return -1;
        }
        return write_file_entry(parent, name, data, size, 0, 0, 0, RAMFS_DEFAULT_FILE_MODE);
    }
    if (directory_only || parent == 0 || name[0] == '\0') {
        return -1;
    }
    if (accounts_check_permission(parent->owner_uid, parent->owner_gid, parent->mode,
                                  ACCOUNT_PERMISSION_WRITE | ACCOUNT_PERMISSION_EXEC) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    return write_file_entry(parent, name, data, size, 0, 0, 0, RAMFS_DEFAULT_FILE_MODE);
}

int ramfs_import_file(const char *path, const void *data, size_t size,
                      uint32_t owner_uid, uint32_t owner_gid, uint16_t mode) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 1, 0, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    if ((entry != 0 && (entry->is_directory || directory_only)) ||
        (entry == 0 && (directory_only || parent == 0 || name[0] == '\0'))) {
        return -1;
    }
    return write_file_entry(parent, name, data, size, 1, owner_uid, owner_gid, mode);
}

int ramfs_remove_file(const char *path) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 0, 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    if (entry == 0 || entry->is_directory || directory_only || name[0] == '\0' || parent == 0) {
        return -1;
    }
    if (accounts_check_permission(entry->owner_uid, entry->owner_gid, entry->mode,
                                  ACCOUNT_PERMISSION_WRITE) != 0 ||
        accounts_check_permission(parent->owner_uid, parent->owner_gid, parent->mode,
                                  ACCOUNT_PERMISSION_WRITE | ACCOUNT_PERMISSION_EXEC) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    if (entry->data != 0) {
        kfree(entry->data);
    }
    memset(entry, 0, sizeof(*entry));
    return 0;
}

static int make_directory(const char *path, int import, uint32_t owner_uid,
                          uint32_t owner_gid, uint16_t mode) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 1, import ? 0 : 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    (void)directory_only;
    if (entry != 0 || parent == 0 || name[0] == '\0' || mode > 0777) {
        return -1;
    }
    if (!import && accounts_check_permission(parent->owner_uid, parent->owner_gid, parent->mode,
                                  ACCOUNT_PERMISSION_WRITE | ACCOUNT_PERMISSION_EXEC) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    struct ramfs_entry *directory = allocate_entry(1);
    char entry_path[RAMFS_PATH_MAX];
    if (directory == 0 || make_entry_path(parent, name, entry_path) != 0) {
        return -1;
    }
    memset(directory, 0, sizeof(*directory));
    directory->used = 1;
    directory->is_directory = 1;
    directory->parent = parent;
    memcpy(directory->name, name, strlen(name) + 1);
    memcpy(directory->path, entry_path, strlen(entry_path) + 1);
    if (import) {
        directory->owner_uid = owner_uid;
        directory->owner_gid = owner_gid;
        directory->mode = mode;
    } else {
        directory->owner_uid = accounts_current_uid();
        directory->owner_gid = accounts_current_gid();
        directory->mode = RAMFS_DEFAULT_DIR_MODE;
    }
    return 0;
}

int ramfs_make_directory(const char *path) {
    return make_directory(path, 0, 0, 0, RAMFS_DEFAULT_DIR_MODE);
}

int ramfs_import_directory(const char *path, uint32_t owner_uid, uint32_t owner_gid,
                           uint16_t mode) {
    return make_directory(path, 1, owner_uid, owner_gid, mode);
}

int ramfs_import_root_mode(uint16_t mode) {
    if (!initialized || mode > 0777) {
        return -1;
    }
    root_directory.mode = mode;
    return 0;
}

int ramfs_remove_directory(const char *path) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 0, 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    (void)directory_only;
    if (entry == 0 || !entry->is_directory || entry == &root_directory ||
        entry == current_directory || parent == 0 || name[0] == '\0') {
        return -1;
    }
    if (accounts_check_permission(parent->owner_uid, parent->owner_gid, parent->mode,
                                  ACCOUNT_PERMISSION_WRITE | ACCOUNT_PERMISSION_EXEC) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    for (size_t index = 0; index < RAMFS_MAX_ENTRIES; ++index) {
        if (entries[index].used && entries[index].parent == entry) {
            return -1;
        }
    }
    memset(entry, 0, sizeof(*entry));
    return 0;
}

int ramfs_change_directory(const char *path) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 0, 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    (void)parent;
    (void)name;
    (void)directory_only;
    if (entry == 0 || !entry->is_directory) {
        return -1;
    }
    if (accounts_check_permission(entry->owner_uid, entry->owner_gid, entry->mode,
                                  ACCOUNT_PERMISSION_EXEC) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    current_directory = entry;
    return 0;
}

const char *ramfs_current_directory(void) {
    return initialized && current_directory != 0 ? current_directory->path : 0;
}

int ramfs_set_mode(const char *path, uint16_t mode) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 0, 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    (void)parent;
    (void)name;
    (void)directory_only;
    if (entry == 0 || mode > 0777) {
        return -1;
    }
    if (accounts_current_uid() != 0 && accounts_current_uid() != entry->owner_uid) {
        return RAMFS_PERMISSION_DENIED;
    }
    entry->mode = mode;
    return 0;
}

void ramfs_clear(void) {
    if (!initialized) {
        return;
    }
    for (size_t index = 0; index < RAMFS_MAX_ENTRIES; ++index) {
        if (entries[index].data != 0) {
            kfree(entries[index].data);
        }
    }
    memset(entries, 0, sizeof(entries));
    reset_root();
}

int ramfs_read_file(const char *path, struct ramfs_file_info *info) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 0, 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    (void)parent;
    (void)name;
    if (entry == 0 || entry->is_directory || directory_only || info == 0) {
        return -1;
    }
    if (accounts_check_permission(entry->owner_uid, entry->owner_gid, entry->mode,
                                  ACCOUNT_PERMISSION_READ) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    fill_info(entry, info);
    return 0;
}

static int resolve_directory(const char *path, struct ramfs_entry **directory) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 0, 1, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    (void)parent;
    (void)name;
    (void)directory_only;
    if (entry == 0 || !entry->is_directory) {
        return -1;
    }
    if (accounts_check_permission(entry->owner_uid, entry->owner_gid, entry->mode,
                                  ACCOUNT_PERMISSION_READ) != 0) {
        return RAMFS_PERMISSION_DENIED;
    }
    *directory = entry;
    return 0;
}

int ramfs_list_count(const char *path, size_t *count) {
    struct ramfs_entry *directory;
    if (count == 0) {
        return -1;
    }
    int status = resolve_directory(path, &directory);
    if (status != 0) {
        return status;
    }
    size_t result = 0;
    for (size_t index = 0; index < RAMFS_MAX_ENTRIES; ++index) {
        if (entries[index].used && entries[index].parent == directory) {
            ++result;
        }
    }
    *count = result;
    return 0;
}

int ramfs_list_get(const char *path, size_t index, struct ramfs_file_info *info) {
    struct ramfs_entry *directory;
    if (info == 0) {
        return -1;
    }
    int status = resolve_directory(path, &directory);
    if (status != 0) {
        return status;
    }
    for (size_t entry_index = 0; entry_index < RAMFS_MAX_ENTRIES; ++entry_index) {
        if (!entries[entry_index].used || entries[entry_index].parent != directory) {
            continue;
        }
        if (index == 0) {
            fill_info(&entries[entry_index], info);
            if (!entries[entry_index].is_directory &&
                accounts_check_permission(entries[entry_index].owner_uid, entries[entry_index].owner_gid,
                                          entries[entry_index].mode, ACCOUNT_PERMISSION_READ) != 0) {
                info->data = 0;
            }
            return 0;
        }
        --index;
    }
    return -1;
}

int ramfs_root_file_name(const char *path, char *name, size_t size) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char resolved_name[RAMFS_NAME_MAX];
    int directory_only;
    int status = resolve_path(path, 1, 0, &entry, &parent, resolved_name, &directory_only);
    if (status != 0 || parent != &root_directory || resolved_name[0] == '\0' ||
        directory_only || (entry != 0 && entry->is_directory) || name == 0 ||
        strlen(resolved_name) >= size) {
        return -1;
    }
    memcpy(name, resolved_name, strlen(resolved_name) + 1);
    return 0;
}

int ramfs_canonical_path(const char *path, char *output, size_t size) {
    struct ramfs_entry *entry;
    struct ramfs_entry *parent;
    char name[RAMFS_NAME_MAX];
    char canonical[RAMFS_PATH_MAX];
    int directory_only;
    if (output == 0 || size == 0) {
        return -1;
    }
    int status = resolve_path(path, 1, 0, &entry, &parent, name, &directory_only);
    if (status != 0) {
        return status;
    }
    (void)directory_only;
    if (entry != 0) {
        if (strlen(entry->path) >= size) {
            return -1;
        }
        memcpy(output, entry->path, strlen(entry->path) + 1);
        return 0;
    }
    if (parent == 0 || name[0] == '\0' || make_entry_path(parent, name, canonical) != 0 ||
        strlen(canonical) >= size) {
        return -1;
    }
    memcpy(output, canonical, strlen(canonical) + 1);
    return 0;
}

size_t ramfs_file_count(void) {
    if (!initialized) {
        return 0;
    }
    size_t count = 0;
    for (size_t index = 0; index < RAMFS_MAX_ENTRIES; ++index) {
        if (entries[index].used && entries[index].parent == &root_directory &&
            !entries[index].is_directory) {
            ++count;
        }
    }
    return count;
}

int ramfs_get_file(size_t index, struct ramfs_file_info *info) {
    if (!initialized || info == 0) {
        return -1;
    }
    for (size_t entry_index = 0; entry_index < RAMFS_MAX_ENTRIES; ++entry_index) {
        if (!entries[entry_index].used || entries[entry_index].parent != &root_directory ||
            entries[entry_index].is_directory) {
            continue;
        }
        if (index == 0) {
            fill_info(&entries[entry_index], info);
            if (accounts_check_permission(entries[entry_index].owner_uid, entries[entry_index].owner_gid,
                                          entries[entry_index].mode, ACCOUNT_PERMISSION_READ) != 0) {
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
    size_t count;
    if (!initialized ||
        ramfs_write_file("selftest.tmp", first, sizeof(first) - 1) != 0 ||
        ramfs_read_file("/selftest.tmp", &info) != 0 ||
        info.size != sizeof(first) - 1 || !bytes_equal(info.data, first, info.size) ||
        info.owner_uid != accounts_current_uid() || info.owner_gid != accounts_current_gid() ||
        info.mode != RAMFS_DEFAULT_FILE_MODE ||
        ramfs_write_file("selftest.tmp", second, sizeof(second) - 1) != 0 ||
        ramfs_read_file("selftest.tmp", &info) != 0 ||
        info.size != sizeof(second) - 1 || !bytes_equal(info.data, second, info.size) ||
        info.owner_uid != accounts_current_uid() || info.mode != RAMFS_DEFAULT_FILE_MODE ||
        ramfs_remove_file("selftest.tmp") != 0 ||
        ramfs_read_file("selftest.tmp", &info) == 0 ||
        ramfs_make_directory("selftest.dir") != 0 ||
        ramfs_write_file("selftest.dir/nested.tmp", first, sizeof(first) - 1) != 0 ||
        ramfs_change_directory("selftest.dir") != 0 ||
        ramfs_write_file("relative.tmp", second, sizeof(second) - 1) != 0 ||
        ramfs_read_file("nested.tmp", &info) != 0 ||
        !bytes_equal(info.data, first, info.size) ||
        ramfs_read_file("../selftest.dir/relative.tmp", &info) != 0 ||
        !bytes_equal(info.data, second, info.size) ||
        ramfs_list_count(".", &count) != 0 || count != 2 ||
        ramfs_change_directory("..") != 0 ||
        ramfs_remove_file("selftest.dir/nested.tmp") != 0 ||
        ramfs_remove_file("selftest.dir/relative.tmp") != 0 ||
        ramfs_remove_directory("selftest.dir") != 0) {
        ramfs_change_directory("/");
        return -1;
    }
    return 0;
}
