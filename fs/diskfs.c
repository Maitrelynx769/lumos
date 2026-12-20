#include "diskfs.h"
#include "ramfs.h"
#include "../drivers/block.h"
#include "../kernel/heap.h"
#include "../kernel/libc.h"

#define DISKFS_VERSION 1
#define DISKFS_MAX_FILES 16
#define DISKFS_FILE_SECTORS 4
#define DISKFS_DATA_START 2
#define DISKFS_MIN_SECTORS (DISKFS_DATA_START + DISKFS_MAX_FILES * DISKFS_FILE_SECTORS)
#define DISKFS_BACKUP_SUPERBLOCK_LBA 66
#define DISKFS_BACKUP_DIRECTORY_LBA 67
#define DISKFS_BACKUP_MIN_SECTORS 68
#define DISKFS_ENTRY_USED 1

struct diskfs_superblock {
    uint8_t magic[8];
    uint32_t version;
    uint32_t entry_count;
    uint32_t max_files;
    uint32_t data_start;
    uint32_t sectors_per_file;
    uint32_t checksum;
    uint32_t sequence;
    uint8_t reserved[476];
} __attribute__((packed));

struct diskfs_entry {
    char name[12];
    uint32_t first_sector;
    uint32_t sector_count;
    uint32_t size;
    uint32_t flags;
    uint32_t reserved;
} __attribute__((packed));

struct diskfs_directory {
    struct diskfs_entry entries[DISKFS_MAX_FILES];
} __attribute__((packed));

_Static_assert(sizeof(struct diskfs_superblock) == BLOCK_SECTOR_SIZE,
               "diskfs superblock must fit in one sector");
_Static_assert(sizeof(struct diskfs_directory) == BLOCK_SECTOR_SIZE,
               "diskfs directory must fit in one sector");

static struct diskfs_superblock superblock;
static struct diskfs_directory directory;
static struct diskfs_superblock backup_superblock;
static struct diskfs_directory backup_directory;
static uint8_t sector_buffer[BLOCK_SECTOR_SIZE];
static int block_ready;
static int backup_ready;
static int active;

static const uint8_t diskfs_magic[8] = {'L', 'U', 'M', 'O', 'S', 'F', 'S', '1'};

static uint32_t metadata_crc32(const void *data, size_t size) {
    const uint8_t *bytes = data;
    uint32_t crc = 0xFFFFFFFFU;
    for (size_t index = 0; index < size; ++index) {
        crc ^= bytes[index];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320U & (uint32_t)-(int32_t)(crc & 1U));
        }
    }
    return crc ^ 0xFFFFFFFFU;
}

static void update_metadata_checksums(void) {
    for (size_t index = 0; index < DISKFS_MAX_FILES; ++index) {
        struct diskfs_entry *entry = &directory.entries[index];
        if (entry->flags == DISKFS_ENTRY_USED) {
            entry->reserved = metadata_crc32(entry, 28);
        }
    }
    superblock.checksum = metadata_crc32(&superblock, 28);
}

static int normalize_name(const char *path, char name[12]) {
    if (path == 0) {
        return -1;
    }
    while (*path == '/') {
        ++path;
    }
    size_t length = strlen(path);
    if (length == 0 || length > DISKFS_MAX_NAME) {
        return -1;
    }
    for (size_t index = 0; index < length; ++index) {
        char character = path[index];
        if (character == '/' || character == '\\' || character < 32 || character == 127) {
            return -1;
        }
        name[index] = character;
    }
    if ((length == 1 && name[0] == '.') ||
        (length == 2 && name[0] == '.' && name[1] == '.')) {
        return -1;
    }
    name[length] = '\0';
    return 0;
}

static int valid_entry_name(const char name[12]) {
    size_t length = 0;
    while (length < 12 && name[length] != '\0') {
        if (length == DISKFS_MAX_NAME || name[length] == '/' || name[length] == '\\' ||
            (uint8_t)name[length] < 32 || (uint8_t)name[length] == 127) {
            return 0;
        }
        ++length;
    }
    if (length == 0 || length > DISKFS_MAX_NAME || name[length] != '\0') {
        return 0;
    }
    return !((length == 1 && name[0] == '.') ||
             (length == 2 && name[0] == '.' && name[1] == '.'));
}

static int valid_superblock(const struct diskfs_superblock *value) {
    for (size_t index = 0; index < sizeof(diskfs_magic); ++index) {
        if (value->magic[index] != diskfs_magic[index]) {
            return 0;
        }
    }
    if (value->version != DISKFS_VERSION || value->entry_count > DISKFS_MAX_FILES ||
        value->max_files != DISKFS_MAX_FILES || value->data_start != DISKFS_DATA_START ||
        value->sectors_per_file != DISKFS_FILE_SECTORS) {
        return 0;
    }
    return value->checksum == 0 || value->checksum == metadata_crc32(value, 28);
}

static int has_diskfs_magic(const struct diskfs_superblock *value) {
    for (size_t index = 0; index < sizeof(diskfs_magic); ++index) {
        if (value->magic[index] != diskfs_magic[index]) {
            return 0;
        }
    }
    return 1;
}

static int validate_directory(const struct diskfs_superblock *sb,
                              const struct diskfs_directory *dir) {
    uint32_t count = 0;
    for (size_t index = 0; index < DISKFS_MAX_FILES; ++index) {
        const struct diskfs_entry *entry = &dir->entries[index];
        if (entry->flags == 0) {
            continue;
        }
        if (entry->flags != DISKFS_ENTRY_USED || !valid_entry_name(entry->name) ||
            entry->first_sector != DISKFS_DATA_START + index * DISKFS_FILE_SECTORS ||
            entry->sector_count != DISKFS_FILE_SECTORS || entry->size > DISKFS_MAX_FILE_SIZE ||
            (entry->reserved != 0 && entry->reserved != metadata_crc32(entry, 28))) {
            return -1;
        }
        ++count;
    }
    return count == sb->entry_count ? 0 : -1;
}

static int read_metadata(uint32_t sb_lba, uint32_t directory_lba,
                         struct diskfs_superblock *sb, struct diskfs_directory *dir) {
    if (block_read_sector(sb_lba, sb) != 0) {
        return -1;
    }
    if (!has_diskfs_magic(sb)) {
        return 0;
    }
    if (block_read_sector(directory_lba, dir) != 0 || !valid_superblock(sb) ||
        validate_directory(sb, dir) != 0) {
        return -1;
    }
    return 1;
}

static struct diskfs_entry *find_entry(const char *name) {
    for (size_t index = 0; index < DISKFS_MAX_FILES; ++index) {
        if (directory.entries[index].flags == DISKFS_ENTRY_USED &&
            strcmp(directory.entries[index].name, name) == 0) {
            return &directory.entries[index];
        }
    }
    return 0;
}

static int sync_metadata(void) {
    ++superblock.sequence;
    update_metadata_checksums();
    if (backup_ready &&
        (block_write_sector(DISKFS_BACKUP_SUPERBLOCK_LBA, &superblock) != 0 ||
         block_write_sector(DISKFS_BACKUP_DIRECTORY_LBA, &directory) != 0)) {
        return -1;
    }
    if (block_write_sector(1, &directory) != 0) {
        return -1;
    }
    return block_write_sector(0, &superblock);
}

static int load_files(void) {
    if (validate_directory(&superblock, &directory) != 0) {
        return -1;
    }
    ramfs_clear();
    for (size_t index = 0; index < DISKFS_MAX_FILES; ++index) {
        const struct diskfs_entry *entry = &directory.entries[index];
        if (entry->flags != DISKFS_ENTRY_USED) {
            continue;
        }
        uint8_t *data = 0;
        if (entry->size > 0) {
            data = kmalloc(entry->size);
            if (data == 0) {
                return -1;
            }
        }
        size_t offset = 0;
        while (offset < entry->size) {
            uint32_t lba = entry->first_sector + (uint32_t)(offset / BLOCK_SECTOR_SIZE);
            if (block_read_sector(lba, sector_buffer) != 0) {
                if (data != 0) {
                    kfree(data);
                }
                return -1;
            }
            size_t remaining = entry->size - offset;
            size_t chunk = remaining < BLOCK_SECTOR_SIZE ? remaining : BLOCK_SECTOR_SIZE;
            memcpy(data + offset, sector_buffer, chunk);
            offset += chunk;
        }
        int result = ramfs_write_file(entry->name, data, entry->size);
        if (data != 0) {
            kfree(data);
        }
        if (result != 0) {
            return -1;
        }
    }
    return 0;
}

static int diskfs_init_with_backend(int nvme_only) {
    active = 0;
    block_ready = 0;
    backup_ready = 0;
    int block_status = nvme_only ? block_init_nvme() : block_init();
    if (block_status != 0) {
        return 0;
    }
    block_ready = 1;
    uint32_t sector_total = block_sector_count();
    if (sector_total < DISKFS_MIN_SECTORS) {
        return -1;
    }
    backup_ready = sector_total >= DISKFS_BACKUP_MIN_SECTORS;
    int primary = read_metadata(0, 1, &superblock, &directory);
    int backup = 0;
    if (backup_ready) {
        backup = read_metadata(DISKFS_BACKUP_SUPERBLOCK_LBA, DISKFS_BACKUP_DIRECTORY_LBA,
                               &backup_superblock, &backup_directory);
    }
    if (primary != 1 && backup != 1) {
        if (primary == 0 && backup == 0) {
            return 0;
        }
        return -1;
    }
    if (backup == 1 && (primary != 1 || backup_superblock.sequence > superblock.sequence)) {
        superblock = backup_superblock;
        directory = backup_directory;
    }
    active = 1;
    if (load_files() != 0) {
        active = 0;
        return -1;
    }
    return 1;
}

int diskfs_init(void) {
    return diskfs_init_with_backend(0);
}

int diskfs_init_nvme(void) {
    return diskfs_init_with_backend(1);
}

int diskfs_format(void) {
    if (!block_ready || block_sector_count() < DISKFS_BACKUP_MIN_SECTORS) {
        return -1;
    }
    backup_ready = 1;
    memset(&superblock, 0, sizeof(superblock));
    memcpy(superblock.magic, diskfs_magic, sizeof(diskfs_magic));
    superblock.version = DISKFS_VERSION;
    superblock.entry_count = 0;
    superblock.max_files = DISKFS_MAX_FILES;
    superblock.data_start = DISKFS_DATA_START;
    superblock.sectors_per_file = DISKFS_FILE_SECTORS;
    superblock.sequence = 1;
    memset(&directory, 0, sizeof(directory));
    update_metadata_checksums();
    if (block_write_sector(DISKFS_BACKUP_SUPERBLOCK_LBA, &superblock) != 0 ||
        block_write_sector(DISKFS_BACKUP_DIRECTORY_LBA, &directory) != 0 ||
        block_write_sector(0, &superblock) != 0 || block_write_sector(1, &directory) != 0) {
        active = 0;
        return -1;
    }
    active = 1;
    ramfs_clear();
    return 0;
}

int diskfs_save_file(const char *path, const void *data, size_t size) {
    char name[12];
    if (!active || normalize_name(path, name) != 0 || size > DISKFS_MAX_FILE_SIZE ||
        (size > 0 && data == 0)) {
        return -1;
    }
    struct diskfs_entry *entry = find_entry(name);
    int is_new = entry == 0;
    struct diskfs_entry previous = {0};
    struct diskfs_entry updated;
    if (is_new) {
        size_t index = 0;
        for (; index < DISKFS_MAX_FILES; ++index) {
            if (directory.entries[index].flags == 0) {
                entry = &directory.entries[index];
                break;
            }
        }
        if (entry == 0 || superblock.entry_count >= DISKFS_MAX_FILES) {
            return -1;
        }
        memset(&updated, 0, sizeof(updated));
        memcpy(updated.name, name, strlen(name) + 1);
        updated.first_sector = DISKFS_DATA_START + (uint32_t)index * DISKFS_FILE_SECTORS;
        updated.sector_count = DISKFS_FILE_SECTORS;
        updated.flags = DISKFS_ENTRY_USED;
    } else {
        previous = *entry;
        updated = *entry;
    }
    updated.size = (uint32_t)size;
    for (size_t sector = 0; sector < DISKFS_FILE_SECTORS; ++sector) {
        memset(sector_buffer, 0, sizeof(sector_buffer));
        size_t offset = sector * BLOCK_SECTOR_SIZE;
        if (offset < size) {
            size_t remaining = size - offset;
            size_t chunk = remaining < BLOCK_SECTOR_SIZE ? remaining : BLOCK_SECTOR_SIZE;
            memcpy(sector_buffer, (const uint8_t *)data + offset, chunk);
        }
        if (block_write_sector(updated.first_sector + (uint32_t)sector, sector_buffer) != 0) {
            return -1;
        }
    }
    if (is_new) {
        ++superblock.entry_count;
    }
    *entry = updated;
    if (sync_metadata() != 0) {
        *entry = previous;
        if (is_new) {
            --superblock.entry_count;
        }
        return -1;
    }
    return 0;
}

int diskfs_delete_file(const char *path) {
    char name[12];
    if (!active || normalize_name(path, name) != 0) {
        return -1;
    }
    struct diskfs_entry *entry = find_entry(name);
    if (entry == 0) {
        return -1;
    }
    struct diskfs_entry previous = *entry;
    uint32_t previous_count = superblock.entry_count;
    memset(entry, 0, sizeof(*entry));
    if (superblock.entry_count > 0) {
        --superblock.entry_count;
    }
    if (sync_metadata() != 0) {
        *entry = previous;
        superblock.entry_count = previous_count;
        return -1;
    }
    return 0;
}

int diskfs_is_active(void) {
    return active;
}
