#include "diskfs.h"
#include "diskfs_v3.h"
#include "ramfs.h"
#include "../drivers/block.h"
#include "../kernel/heap.h"
#include "../kernel/libc.h"

#define DISKFS_LEGACY_VERSION 1
#define DISKFS_VERSION 2
#define DISKFS_MAX_FILES 16
#define DISKFS_FILE_SECTORS 4
#define DISKFS_DATA_START 2
#define DISKFS_SECOND_DATA_START 68
#define DISKFS_MIN_SECTORS (DISKFS_DATA_START + DISKFS_MAX_FILES * DISKFS_FILE_SECTORS)
#define DISKFS_V2_MIN_SECTORS (DISKFS_SECOND_DATA_START + DISKFS_MAX_FILES * DISKFS_FILE_SECTORS)
#define DISKFS_BACKUP_SUPERBLOCK_LBA 66
#define DISKFS_BACKUP_DIRECTORY_LBA 67
#define DISKFS_BACKUP_MIN_SECTORS 68
#define DISKFS_ENTRY_USED 1U
#define DISKFS_ENTRY_SECOND_SLOT (1U << 31)
#define DISKFS_JOURNAL_VERSION 1
#define DISKFS_JOURNAL_START 132
#define DISKFS_JOURNAL_SLOT_SECTORS 3
#define DISKFS_JOURNAL_SLOTS 2
#define DISKFS_JOURNAL_MIN_SECTORS (DISKFS_JOURNAL_START + DISKFS_JOURNAL_SLOTS * DISKFS_JOURNAL_SLOT_SECTORS)
#define DISKFS_JOURNAL_COMMITTED 0x434F4D4DU

struct diskfs_superblock {
    uint8_t magic[8];
    uint32_t version;
    uint32_t entry_count;
    uint32_t max_files;
    uint32_t data_start;
    uint32_t sectors_per_file;
    uint32_t checksum;
    uint32_t sequence;
    uint32_t directory_checksum;
    uint8_t reserved[472];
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

struct diskfs_journal_header {
    uint8_t magic[8];
    uint32_t version;
    uint32_t sequence;
    uint32_t committed;
    uint32_t superblock_checksum;
    uint32_t directory_checksum;
    uint32_t checksum;
    uint8_t reserved[480];
} __attribute__((packed));

_Static_assert(sizeof(struct diskfs_superblock) == BLOCK_SECTOR_SIZE,
               "diskfs superblock must fit in one sector");
_Static_assert(sizeof(struct diskfs_directory) == BLOCK_SECTOR_SIZE,
               "diskfs directory must fit in one sector");
_Static_assert(sizeof(struct diskfs_journal_header) == BLOCK_SECTOR_SIZE,
               "diskfs journal header must fit in one sector");

struct diskfs_fsck_copy {
    int status;
    struct diskfs_superblock sb;
    struct diskfs_directory dir;
};

static struct diskfs_superblock superblock;
static struct diskfs_directory directory;
static struct diskfs_superblock backup_superblock;
static struct diskfs_directory backup_directory;
static struct diskfs_journal_header journal_headers[DISKFS_JOURNAL_SLOTS];
static struct diskfs_superblock journal_superblocks[DISKFS_JOURNAL_SLOTS];
static struct diskfs_directory journal_directories[DISKFS_JOURNAL_SLOTS];
static int journal_valid[DISKFS_JOURNAL_SLOTS];
static struct diskfs_fsck_copy fsck_copies[2 + DISKFS_JOURNAL_SLOTS];
static struct diskfs_journal_header fsck_journal_headers[DISKFS_JOURNAL_SLOTS];
static struct diskfs_superblock fsck_best_superblock;
static struct diskfs_directory fsck_best_directory;
static uint8_t sector_buffer[BLOCK_SECTOR_SIZE];
static int block_ready;
static int backup_ready;
static int journal_ready;
static int active;

static const uint8_t diskfs_magic[8] = {'L', 'U', 'M', 'O', 'S', 'F', 'S', '1'};
static const uint8_t diskfs_journal_magic[8] = {'L', 'U', 'M', 'O', 'S', 'J', 'O', 'U'};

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

static uint32_t superblock_crc(const struct diskfs_superblock *value) {
    uint8_t input[36];
    memcpy(input, value, 28);
    memcpy(input + 28, &value->sequence, sizeof(value->sequence));
    memcpy(input + 32, &value->directory_checksum, sizeof(value->directory_checksum));
    return metadata_crc32(input, sizeof(input));
}

static void update_metadata_checksums(void) {
    for (size_t index = 0; index < DISKFS_MAX_FILES; ++index) {
        struct diskfs_entry *entry = &directory.entries[index];
        if ((entry->flags & DISKFS_ENTRY_USED) != 0) {
            entry->reserved = metadata_crc32(entry, 28);
        }
    }
    if (superblock.version >= DISKFS_VERSION) {
        superblock.directory_checksum = metadata_crc32(&directory, sizeof(directory));
        superblock.checksum = superblock_crc(&superblock);
    } else {
        superblock.directory_checksum = 0;
        superblock.checksum = metadata_crc32(&superblock, 28);
    }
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
    if ((value->version != DISKFS_LEGACY_VERSION && value->version != DISKFS_VERSION) ||
        value->entry_count > DISKFS_MAX_FILES || value->max_files != DISKFS_MAX_FILES ||
        value->data_start != DISKFS_DATA_START ||
        value->sectors_per_file != DISKFS_FILE_SECTORS) {
        return 0;
    }
    if (value->version == DISKFS_LEGACY_VERSION) {
        return value->checksum == 0 || value->checksum == metadata_crc32(value, 28);
    }
    return value->checksum == superblock_crc(value);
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
    int legacy = sb->version == DISKFS_LEGACY_VERSION;
    for (size_t index = 0; index < DISKFS_MAX_FILES; ++index) {
        const struct diskfs_entry *entry = &dir->entries[index];
        if (entry->flags == 0) {
            continue;
        }
        uint32_t expected_sector = DISKFS_DATA_START + (uint32_t)index * DISKFS_FILE_SECTORS;
        if (!legacy && (entry->flags & DISKFS_ENTRY_SECOND_SLOT) != 0) {
            expected_sector = DISKFS_SECOND_DATA_START + (uint32_t)index * DISKFS_FILE_SECTORS;
        }
        if ((entry->flags & DISKFS_ENTRY_USED) == 0 ||
            (legacy && entry->flags != DISKFS_ENTRY_USED) ||
            (!legacy && (entry->flags & ~(DISKFS_ENTRY_USED | DISKFS_ENTRY_SECOND_SLOT)) != 0) ||
            !valid_entry_name(entry->name) || entry->first_sector != expected_sector ||
            entry->sector_count != DISKFS_FILE_SECTORS || entry->size > DISKFS_MAX_FILE_SIZE ||
            (entry->reserved != 0 && entry->reserved != metadata_crc32(entry, 28)) ||
            (!legacy && entry->reserved != metadata_crc32(entry, 28))) {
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
    if (sb->version >= DISKFS_VERSION &&
        sb->directory_checksum != metadata_crc32(dir, sizeof(*dir))) {
        return -1;
    }
    return 1;
}

static uint32_t journal_header_crc(const struct diskfs_journal_header *value) {
    return metadata_crc32(value, 28);
}

static int valid_journal_header(const struct diskfs_journal_header *value) {
    for (size_t index = 0; index < sizeof(diskfs_journal_magic); ++index) {
        if (value->magic[index] != diskfs_journal_magic[index]) {
            return 0;
        }
    }
    return value->version == DISKFS_JOURNAL_VERSION &&
           value->committed == DISKFS_JOURNAL_COMMITTED && value->sequence != 0 &&
           value->checksum == journal_header_crc(value);
}

static uint32_t journal_lba(int slot, int part) {
    return DISKFS_JOURNAL_START + (uint32_t)slot * DISKFS_JOURNAL_SLOT_SECTORS + (uint32_t)part;
}

static int read_journal_slot(int slot, struct diskfs_journal_header *header,
                             struct diskfs_superblock *sb, struct diskfs_directory *dir) {
    uint32_t lba = journal_lba(slot, 0);
    if (block_read_sector(lba, header) != 0) {
        return -1;
    }
    if (!valid_journal_header(header)) {
        return 0;
    }
    if (block_read_sector(lba + 1, sb) != 0 || block_read_sector(lba + 2, dir) != 0) {
        return -1;
    }
    if (header->superblock_checksum != metadata_crc32(sb, sizeof(*sb)) ||
        header->directory_checksum != metadata_crc32(dir, sizeof(*dir)) ||
        header->sequence != sb->sequence || sb->version < DISKFS_VERSION ||
        !valid_superblock(sb) || validate_directory(sb, dir) != 0 ||
        sb->directory_checksum != metadata_crc32(dir, sizeof(*dir))) {
        return 0;
    }
    return 1;
}

static struct diskfs_entry *find_entry(const char *name) {
    for (size_t index = 0; index < DISKFS_MAX_FILES; ++index) {
        if ((directory.entries[index].flags & DISKFS_ENTRY_USED) != 0 &&
            strcmp(directory.entries[index].name, name) == 0) {
            return &directory.entries[index];
        }
    }
    return 0;
}

static int choose_journal_slot(void) {
    if (!journal_valid[0] && !journal_valid[1]) {
        return -1;
    }
    if (!journal_valid[0]) {
        return 1;
    }
    if (!journal_valid[1]) {
        return 0;
    }
    return journal_headers[0].sequence <= journal_headers[1].sequence ? 0 : 1;
}

static int write_journal_slot(int slot, const struct diskfs_superblock *sb,
                              const struct diskfs_directory *dir) {
    struct diskfs_journal_header header;
    uint32_t lba = journal_lba(slot, 0);
    journal_valid[slot] = 0;
    journal_ready = journal_valid[0] || journal_valid[1];
    memset(&header, 0, sizeof(header));
    memcpy(header.magic, diskfs_journal_magic, sizeof(header.magic));
    header.version = DISKFS_JOURNAL_VERSION;
    header.sequence = sb->sequence;
    header.superblock_checksum = metadata_crc32(sb, sizeof(*sb));
    header.directory_checksum = metadata_crc32(dir, sizeof(*dir));
    header.checksum = journal_header_crc(&header);
    if (block_write_sector(lba, &header) != 0 ||
        block_write_sector(lba + 1, sb) != 0 || block_write_sector(lba + 2, dir) != 0) {
        return -1;
    }
    header.committed = DISKFS_JOURNAL_COMMITTED;
    header.checksum = journal_header_crc(&header);
    if (block_write_sector(lba, &header) != 0) {
        return -1;
    }
    journal_headers[slot] = header;
    journal_superblocks[slot] = *sb;
    journal_directories[slot] = *dir;
    journal_valid[slot] = 1;
    journal_ready = 1;
    return 0;
}

static int sync_metadata(void) {
    ++superblock.sequence;
    update_metadata_checksums();
    if (journal_ready && (journal_valid[0] || journal_valid[1])) {
        int slot = choose_journal_slot();
        if (slot < 0 || write_journal_slot(slot, &superblock, &directory) != 0) {
            return -1;
        }
        if (backup_ready) {
            (void)block_write_sector(DISKFS_BACKUP_DIRECTORY_LBA, &directory);
            (void)block_write_sector(DISKFS_BACKUP_SUPERBLOCK_LBA, &superblock);
        }
        (void)block_write_sector(1, &directory);
        (void)block_write_sector(0, &superblock);
        return 0;
    }
    if (backup_ready) {
        if (block_write_sector(DISKFS_BACKUP_DIRECTORY_LBA, &directory) != 0 ||
            block_write_sector(DISKFS_BACKUP_SUPERBLOCK_LBA, &superblock) != 0) {
            return -1;
        }
        block_write_sector(1, &directory);
        block_write_sector(0, &superblock);
        return 0;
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
        if ((entry->flags & DISKFS_ENTRY_USED) == 0) {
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
        int result = ramfs_import_file(entry->name, data, entry->size, 0, 0, 0644);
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
    diskfs_v3_reset();
    active = 0;
    block_ready = 0;
    backup_ready = 0;
    journal_ready = 0;
    journal_valid[0] = 0;
    journal_valid[1] = 0;
    int block_status = nvme_only ? block_init_nvme() : block_init();
    if (block_status != 0) {
        return 0;
    }
    block_ready = 1;
    uint32_t sector_total = block_sector_count();
    if (diskfs_v3_probe()) {
        return diskfs_v3_init();
    }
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
    int have_metadata = primary == 1 || backup == 1;
    if (backup == 1 && (primary != 1 || backup_superblock.sequence > superblock.sequence)) {
        superblock = backup_superblock;
        directory = backup_directory;
    }
    int have_journal = 0;
    if (sector_total >= DISKFS_JOURNAL_MIN_SECTORS) {
        for (size_t slot = 0; slot < DISKFS_JOURNAL_SLOTS; ++slot) {
            int status = read_journal_slot((int)slot, &journal_headers[slot],
                                           &journal_superblocks[slot], &journal_directories[slot]);
            if (status == 1) {
                journal_valid[slot] = 1;
                have_journal = 1;
            }
        }
    }
    if (have_journal) {
        journal_ready = 1;
        for (size_t slot = 0; slot < DISKFS_JOURNAL_SLOTS; ++slot) {
            if (journal_valid[slot] &&
                (!have_metadata || journal_superblocks[slot].sequence >= superblock.sequence)) {
                superblock = journal_superblocks[slot];
                directory = journal_directories[slot];
                have_metadata = 1;
            }
        }
    }
    if (!have_metadata) {
        if (primary == 0 && backup == 0 && !have_journal) {
            return 0;
        }
        return -1;
    }
    if (superblock.version >= DISKFS_VERSION && sector_total < DISKFS_V2_MIN_SECTORS) {
        return -1;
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
    diskfs_v3_reset();
    if (!block_ready || block_sector_count() < DISKFS_JOURNAL_MIN_SECTORS) {
        return -1;
    }
    if (diskfs_v3_invalidate() != 0) {
        active = 0;
        return -1;
    }
    backup_ready = 1;
    journal_ready = 0;
    journal_valid[0] = 0;
    journal_valid[1] = 0;
    memset(sector_buffer, 0, sizeof(sector_buffer));
    if (block_write_sector(journal_lba(0, 0), sector_buffer) != 0 ||
        block_write_sector(journal_lba(1, 0), sector_buffer) != 0) {
        active = 0;
        return -1;
    }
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
    if (block_write_sector(DISKFS_BACKUP_DIRECTORY_LBA, &directory) != 0 ||
        block_write_sector(DISKFS_BACKUP_SUPERBLOCK_LBA, &superblock) != 0 ||
        block_write_sector(1, &directory) != 0 || block_write_sector(0, &superblock) != 0) {
        active = 0;
        return -1;
    }
    if (write_journal_slot(0, &superblock, &directory) != 0) {
        active = 0;
        return -1;
    }
    active = 1;
    ramfs_clear();
    return 0;
}

int diskfs_format_v3(void) {
    int status = diskfs_v3_format();
    if (status == 0) {
        active = 0;
    }
    return status;
}

int diskfs_version(void) {
    if (diskfs_v3_is_active()) {
        return DISKFS_VERSION_V3;
    }
    return active ? superblock.version : 0;
}

static int write_data_slots(uint32_t first_sector, const void *data, size_t size) {
    for (size_t sector = 0; sector < DISKFS_FILE_SECTORS; ++sector) {
        memset(sector_buffer, 0, sizeof(sector_buffer));
        size_t offset = sector * BLOCK_SECTOR_SIZE;
        if (offset < size) {
            size_t remaining = size - offset;
            size_t chunk = remaining < BLOCK_SECTOR_SIZE ? remaining : BLOCK_SECTOR_SIZE;
            memcpy(sector_buffer, (const uint8_t *)data + offset, chunk);
        }
        if (block_write_sector(first_sector + (uint32_t)sector, sector_buffer) != 0) {
            return -1;
        }
    }
    return 0;
}

int diskfs_save_file(const char *path, const void *data, size_t size) {
    if (diskfs_v3_is_active()) {
        return diskfs_v3_save_file(path, data, size);
    }
    char name[12];
    if (!active || superblock.version < DISKFS_VERSION || normalize_name(path, name) != 0 ||
        size > DISKFS_MAX_FILE_SIZE || (size > 0 && data == 0)) {
        return -1;
    }
    struct diskfs_superblock previous_superblock = superblock;
    struct diskfs_directory previous_directory = directory;
    struct diskfs_entry *entry = find_entry(name);
    int is_new = entry == 0;
    size_t index = 0;
    if (is_new) {
        for (; index < DISKFS_MAX_FILES; ++index) {
            if (directory.entries[index].flags == 0) {
                break;
            }
        }
        if (index == DISKFS_MAX_FILES || superblock.entry_count >= DISKFS_MAX_FILES) {
            return -1;
        }
    } else {
        index = (size_t)(entry - directory.entries);
    }

    struct diskfs_entry updated;
    memset(&updated, 0, sizeof(updated));
    if (!is_new) {
        updated = *entry;
    }
    memcpy(updated.name, name, strlen(name) + 1);
    updated.sector_count = DISKFS_FILE_SECTORS;
    updated.flags = DISKFS_ENTRY_USED;
    if (!is_new && (entry->flags & DISKFS_ENTRY_SECOND_SLOT) != 0) {
        updated.first_sector = DISKFS_DATA_START + (uint32_t)index * DISKFS_FILE_SECTORS;
    } else if (!is_new) {
        updated.first_sector = DISKFS_SECOND_DATA_START + (uint32_t)index * DISKFS_FILE_SECTORS;
        updated.flags |= DISKFS_ENTRY_SECOND_SLOT;
    } else {
        updated.first_sector = DISKFS_DATA_START + (uint32_t)index * DISKFS_FILE_SECTORS;
    }
    updated.size = (uint32_t)size;
    if (write_data_slots(updated.first_sector, data, size) != 0) {
        return -1;
    }
    if (is_new) {
        ++superblock.entry_count;
    }
    directory.entries[index] = updated;
    if (sync_metadata() != 0) {
        superblock = previous_superblock;
        directory = previous_directory;
        return -1;
    }
    return 0;
}

int diskfs_delete_file(const char *path) {
    if (diskfs_v3_is_active()) {
        return diskfs_v3_delete_file(path);
    }
    char name[12];
    if (!active || superblock.version < DISKFS_VERSION || normalize_name(path, name) != 0) {
        return -1;
    }
    struct diskfs_entry *entry = find_entry(name);
    if (entry == 0) {
        return -1;
    }
    struct diskfs_superblock previous_superblock = superblock;
    struct diskfs_directory previous_directory = directory;
    size_t index = (size_t)(entry - directory.entries);
    memset(&directory.entries[index], 0, sizeof(directory.entries[index]));
    if (superblock.entry_count > 0) {
        --superblock.entry_count;
    }
    if (sync_metadata() != 0) {
        superblock = previous_superblock;
        directory = previous_directory;
        return -1;
    }
    return 0;
}

int diskfs_make_directory(const char *path) {
    if (diskfs_v3_is_active()) {
        return diskfs_v3_make_directory(path);
    }
    return -1;
}

int diskfs_remove_directory(const char *path) {
    if (diskfs_v3_is_active()) {
        return diskfs_v3_remove_directory(path);
    }
    return -1;
}

int diskfs_set_mode(const char *path, uint16_t mode) {
    if (diskfs_v3_is_active()) {
        return diskfs_v3_set_mode(path, mode);
    }
    return -1;
}

static int fsck_state_different(const struct diskfs_fsck_copy *left,
                                const struct diskfs_fsck_copy *right) {
    return metadata_crc32(&left->sb, sizeof(left->sb)) !=
           metadata_crc32(&right->sb, sizeof(right->sb)) ||
           metadata_crc32(&left->dir, sizeof(left->dir)) !=
           metadata_crc32(&right->dir, sizeof(right->dir));
}

int diskfs_fsck(int repair) {
    if (diskfs_v3_probe()) {
        return diskfs_v3_fsck(repair);
    }
    if (!block_ready) {
        return DISKFS_FSCK_ERROR;
    }
    uint32_t sector_total = block_sector_count();
    if (sector_total < DISKFS_MIN_SECTORS) {
        return DISKFS_FSCK_ERROR;
    }
    for (size_t index = 0; index < 2 + DISKFS_JOURNAL_SLOTS; ++index) {
        fsck_copies[index].status = 0;
    }
    fsck_copies[0].status = read_metadata(0, 1, &fsck_copies[0].sb, &fsck_copies[0].dir);
    if (sector_total >= DISKFS_BACKUP_MIN_SECTORS) {
        fsck_copies[1].status = read_metadata(DISKFS_BACKUP_SUPERBLOCK_LBA,
                                              DISKFS_BACKUP_DIRECTORY_LBA,
                                              &fsck_copies[1].sb, &fsck_copies[1].dir);
    }
    if (sector_total >= DISKFS_JOURNAL_MIN_SECTORS) {
        for (size_t slot = 0; slot < DISKFS_JOURNAL_SLOTS; ++slot) {
            fsck_copies[2 + slot].status = read_journal_slot(
                (int)slot, &fsck_journal_headers[slot], &fsck_copies[2 + slot].sb,
                &fsck_copies[2 + slot].dir);
        }
    }

    int valid_count = 0;
    int metadata_count = 0;
    int journal_count = 0;
    int have_best = 0;
    uint32_t newest_metadata = 0;
    uint32_t newest_journal = 0;
    for (size_t index = 0; index < 2 + DISKFS_JOURNAL_SLOTS; ++index) {
        if (fsck_copies[index].status != 1) {
            continue;
        }
        ++valid_count;
        uint32_t sequence = fsck_copies[index].sb.sequence;
        if (index < 2) {
            ++metadata_count;
            if (sequence > newest_metadata) {
                newest_metadata = sequence;
            }
        } else {
            ++journal_count;
            if (sequence > newest_journal) {
                newest_journal = sequence;
            }
        }
        if (!have_best || sequence > fsck_best_superblock.sequence ||
            (sequence == fsck_best_superblock.sequence && index >= 2)) {
            fsck_best_superblock = fsck_copies[index].sb;
            fsck_best_directory = fsck_copies[index].dir;
            have_best = 1;
        }
    }
    if (valid_count == 0 || !have_best) {
        return DISKFS_FSCK_ERROR;
    }

    int errors = 0;
    int primary_v2 = fsck_copies[0].status == 1 &&
                     fsck_copies[0].sb.version >= DISKFS_VERSION;
    if (fsck_copies[0].status != 1 || fsck_copies[1].status == -1) {
        errors = 1;
    }
    if (sector_total >= DISKFS_BACKUP_MIN_SECTORS && fsck_copies[1].status == 0 &&
        (primary_v2 || journal_count > 0)) {
        errors = 1;
    }
    for (size_t index = 2; index < 2 + DISKFS_JOURNAL_SLOTS; ++index) {
        if (fsck_copies[index].status == -1) {
            errors = 1;
        }
    }
    if (newest_journal > newest_metadata || metadata_count == 0) {
        errors = 1;
    }
    for (size_t left = 0; left < 2 + DISKFS_JOURNAL_SLOTS; ++left) {
        if (fsck_copies[left].status != 1) {
            continue;
        }
        for (size_t right = left + 1; right < 2 + DISKFS_JOURNAL_SLOTS; ++right) {
            if (fsck_copies[right].status == 1 &&
                fsck_copies[left].sb.sequence == fsck_copies[right].sb.sequence &&
                fsck_state_different(&fsck_copies[left], &fsck_copies[right])) {
                errors = 1;
            }
        }
    }
    if (!errors) {
        return DISKFS_FSCK_OK;
    }
    if (!repair || fsck_best_superblock.version < DISKFS_VERSION ||
        sector_total < DISKFS_BACKUP_MIN_SECTORS) {
        return repair ? DISKFS_FSCK_ERROR : DISKFS_FSCK_ERRORS;
    }
    if (block_write_sector(DISKFS_BACKUP_DIRECTORY_LBA, &fsck_best_directory) != 0 ||
        block_write_sector(DISKFS_BACKUP_SUPERBLOCK_LBA, &fsck_best_superblock) != 0 ||
        block_write_sector(1, &fsck_best_directory) != 0 ||
        block_write_sector(0, &fsck_best_superblock) != 0) {
        return DISKFS_FSCK_ERROR;
    }
    return DISKFS_FSCK_REPAIRED;
}

int diskfs_is_active(void) {
    return active || diskfs_v3_is_active();
}

int diskfs_is_read_only(void) {
    if (diskfs_v3_is_active()) {
        return 0;
    }
    return active && superblock.version < DISKFS_VERSION;
}
