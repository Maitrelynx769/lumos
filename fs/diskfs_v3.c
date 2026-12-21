#include "diskfs_v3.h"
#include "diskfs.h"
#include "ramfs.h"
#include "../drivers/block.h"
#include "../kernel/accounts.h"
#include "../kernel/heap.h"
#include "../kernel/libc.h"

#define V3_VERSION 3
#define V3_MAX_FILES 16
#define V3_MAX_DIRS 16
#define V3_MAX_ENTRIES 32
#define V3_FILE_SECTORS 4
#define V3_RECORD_SIZE 192
#define V3_DIRECTORY_SECTORS 12
#define V3_DATA_START 26
#define V3_SECOND_DATA_START 90
#define V3_BACKUP_SB_LBA 13
#define V3_BACKUP_DIR_LBA 14
#define V3_JOURNAL_START 154
#define V3_JOURNAL_SLOT_SECTORS 14
#define V3_JOURNAL_SLOTS 2
#define V3_MIN_SECTORS 182
#define V3_ENTRY_USED 1U
#define V3_ENTRY_DIRECTORY (1U << 1)
#define V3_ENTRY_SECOND_SLOT (1U << 31)
#define V3_JOURNAL_COMMITTED 0x434F4D4DU
#define V3_PATH_MAX 128
#define V3_NAME_MAX 32

struct v3_superblock {
    uint8_t magic[8];
    uint32_t version;
    uint32_t entry_count;
    uint32_t max_files;
    uint32_t data_start;
    uint32_t sectors_per_file;
    uint32_t checksum;
    uint32_t sequence;
    uint32_t directory_checksum;
    uint32_t root_mode;
    uint8_t reserved[468];
} __attribute__((packed));

struct v3_entry {
    char path[V3_PATH_MAX];
    char name[V3_NAME_MAX];
    uint32_t first_sector;
    uint32_t sector_count;
    uint32_t size;
    uint32_t flags;
    uint32_t owner_uid;
    uint32_t owner_gid;
    uint32_t mode;
    uint32_t reserved;
} __attribute__((packed));

struct v3_directory {
    struct v3_entry entries[V3_MAX_ENTRIES];
} __attribute__((packed));

struct v3_journal_header {
    uint8_t magic[8];
    uint32_t version;
    uint32_t sequence;
    uint32_t committed;
    uint32_t superblock_checksum;
    uint32_t directory_checksum;
    uint32_t checksum;
    uint8_t reserved[480];
} __attribute__((packed));

_Static_assert(sizeof(struct v3_superblock) == BLOCK_SECTOR_SIZE,
               "v3 superblock must fit in one sector");
_Static_assert(sizeof(struct v3_entry) == V3_RECORD_SIZE,
               "v3 entry has an invalid size");
_Static_assert(sizeof(struct v3_directory) == V3_DIRECTORY_SECTORS * BLOCK_SECTOR_SIZE,
               "v3 directory has an invalid size");
_Static_assert(sizeof(struct v3_journal_header) == BLOCK_SECTOR_SIZE,
               "v3 journal header must fit in one sector");

static struct v3_superblock superblock;
static struct v3_directory directory;
static struct v3_superblock backup_superblock;
static struct v3_directory backup_directory;
static struct v3_journal_header journal_headers[V3_JOURNAL_SLOTS];
static struct v3_superblock journal_superblocks[V3_JOURNAL_SLOTS];
static struct v3_directory journal_directories[V3_JOURNAL_SLOTS];
static int journal_valid[V3_JOURNAL_SLOTS];
static uint8_t sector_buffer[BLOCK_SECTOR_SIZE];
static int block_ready;
static int backup_ready;
static int journal_ready;
static int active;

static const uint8_t v3_magic[8] = {'L', 'U', 'M', 'O', 'S', 'F', 'S', '1'};
static const uint8_t v3_journal_magic[8] = {'L', 'U', 'M', 'O', 'S', 'J', '3', 'U'};

static uint32_t v3_crc32(const void *data, size_t size) {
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

static uint32_t v3_superblock_crc(const struct v3_superblock *value) {
    uint8_t input[40];
    memcpy(input, value, 28);
    memcpy(input + 28, &value->sequence, sizeof(value->sequence));
    memcpy(input + 32, &value->directory_checksum, sizeof(value->directory_checksum));
    memcpy(input + 36, &value->root_mode, sizeof(value->root_mode));
    return v3_crc32(input, sizeof(input));
}

static void update_checksums(void) {
    for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
        struct v3_entry *entry = &directory.entries[index];
        if ((entry->flags & V3_ENTRY_USED) != 0) {
            entry->reserved = v3_crc32(entry, 188);
        }
    }
    superblock.directory_checksum = v3_crc32(&directory, sizeof(directory));
    superblock.checksum = v3_superblock_crc(&superblock);
}

static int valid_path(const char *path, const char *name) {
    size_t path_length = strlen(path);
    size_t name_length = strlen(name);
    if (path_length < 2 || path_length >= V3_PATH_MAX || path[0] != '/' ||
        path[path_length - 1] == '/' || name_length == 0 || name_length >= V3_NAME_MAX ||
        name_length >= path_length || path[path_length - name_length - 1] != '/' ||
        strcmp(path + path_length - name_length, name) != 0) {
        return 0;
    }
    size_t component = 1;
    for (size_t index = 1; index <= path_length; ++index) {
        uint8_t character = (uint8_t)path[index];
        if (character == '/' || character == '\0') {
            size_t length = index - component;
            if (length == 0 || (length == 1 && path[component] == '.') ||
                (length == 2 && path[component] == '.' && path[component + 1] == '.')) {
                return 0;
            }
            component = index + 1;
            continue;
        }
        if (character < 32 || character == 127 || character == '\\') {
            return 0;
        }
    }
    for (size_t index = 0; index < name_length; ++index) {
        uint8_t character = (uint8_t)name[index];
        if (character < 32 || character == 127 || character == '\\' || character == '/') {
            return 0;
        }
    }
    return 1;
}

static void get_parent_path(const char *path, char *parent) {
    size_t length = strlen(path);
    size_t slash = length;
    while (slash > 0 && path[slash - 1] != '/') {
        --slash;
    }
    if (slash <= 1) {
        parent[0] = '/';
        parent[1] = '\0';
        return;
    }
    size_t parent_length = slash - 1;
    memcpy(parent, path, parent_length);
    parent[parent_length] = '\0';
}

static int path_depth(const char *path) {
    int depth = 0;
    for (size_t index = 0; path[index] != '\0'; ++index) {
        if (path[index] == '/') {
            ++depth;
        }
    }
    return depth;
}

static int valid_superblock(const struct v3_superblock *value) {
    for (size_t index = 0; index < sizeof(v3_magic); ++index) {
        if (value->magic[index] != v3_magic[index]) {
            return 0;
        }
    }
    return value->version == V3_VERSION && value->entry_count <= V3_MAX_ENTRIES &&
           value->max_files == V3_MAX_FILES && value->data_start == V3_DATA_START &&
           value->sectors_per_file == V3_FILE_SECTORS && value->root_mode <= 0777 &&
           value->checksum == v3_superblock_crc(value);
}

static int entry_slot(const struct v3_entry *entry, uint32_t *slot, int *second) {
    uint32_t first = entry->first_sector;
    if (first >= V3_DATA_START && first < V3_DATA_START + V3_MAX_FILES * V3_FILE_SECTORS &&
        (first - V3_DATA_START) % V3_FILE_SECTORS == 0) {
        *slot = (first - V3_DATA_START) / V3_FILE_SECTORS;
        *second = 0;
        return 0;
    }
    if (first >= V3_SECOND_DATA_START &&
        first < V3_SECOND_DATA_START + V3_MAX_FILES * V3_FILE_SECTORS &&
        (first - V3_SECOND_DATA_START) % V3_FILE_SECTORS == 0) {
        *slot = (first - V3_SECOND_DATA_START) / V3_FILE_SECTORS;
        *second = 1;
        return 0;
    }
    return -1;
}

static int validate_directory(const struct v3_superblock *sb,
                              const struct v3_directory *dir) {
    uint32_t count = 0;
    uint32_t files = 0;
    uint32_t directories = 0;
    for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
        const struct v3_entry *entry = &dir->entries[index];
        if ((entry->flags & V3_ENTRY_USED) == 0) {
            if (entry->flags != 0) {
                return -1;
            }
            continue;
        }
        ++count;
        int is_directory = (entry->flags & V3_ENTRY_DIRECTORY) != 0;
        if (!valid_path(entry->path, entry->name) || entry->mode > 0777 ||
            entry->reserved != v3_crc32(entry, 188) ||
            (entry->flags & ~(V3_ENTRY_USED | V3_ENTRY_DIRECTORY | V3_ENTRY_SECOND_SLOT)) != 0) {
            return -1;
        }
        for (size_t other = 0; other < index; ++other) {
            if ((dir->entries[other].flags & V3_ENTRY_USED) != 0 &&
                strcmp(dir->entries[other].path, entry->path) == 0) {
                return -1;
            }
        }
        char parent[V3_PATH_MAX];
        get_parent_path(entry->path, parent);
        if (strcmp(parent, "/") != 0) {
            int parent_found = 0;
            for (size_t other = 0; other < V3_MAX_ENTRIES; ++other) {
                if ((dir->entries[other].flags & V3_ENTRY_USED) != 0 &&
                    (dir->entries[other].flags & V3_ENTRY_DIRECTORY) != 0 &&
                    strcmp(dir->entries[other].path, parent) == 0) {
                    parent_found = 1;
                    break;
                }
            }
            if (!parent_found) {
                return -1;
            }
        }
        if (is_directory) {
            ++directories;
            if ((entry->flags & V3_ENTRY_SECOND_SLOT) != 0 || entry->first_sector != 0 ||
                entry->sector_count != 0 || entry->size != 0) {
                return -1;
            }
        } else {
            uint32_t slot;
            int second;
            ++files;
            if ((entry->flags & V3_ENTRY_DIRECTORY) != 0 || entry->sector_count != V3_FILE_SECTORS ||
                entry->size > 2048 || entry_slot(entry, &slot, &second) != 0) {
                return -1;
            }
            for (size_t other = 0; other < index; ++other) {
                const struct v3_entry *previous = &dir->entries[other];
                if ((previous->flags & V3_ENTRY_USED) != 0 &&
                    (previous->flags & V3_ENTRY_DIRECTORY) == 0) {
                    uint32_t previous_slot;
                    int previous_second;
                    if (entry_slot(previous, &previous_slot, &previous_second) == 0 &&
                        previous_slot == slot) {
                        return -1;
                    }
                }
            }
        }
    }
    return count == sb->entry_count && files <= V3_MAX_FILES && directories <= V3_MAX_DIRS ? 0 : -1;
}

static int read_directory(uint32_t lba, struct v3_directory *dir) {
    for (size_t sector = 0; sector < V3_DIRECTORY_SECTORS; ++sector) {
        if (block_read_sector(lba + (uint32_t)sector,
                              (uint8_t *)dir + sector * BLOCK_SECTOR_SIZE) != 0) {
            return -1;
        }
    }
    return 0;
}

static int write_directory(uint32_t lba, const struct v3_directory *dir) {
    for (size_t sector = 0; sector < V3_DIRECTORY_SECTORS; ++sector) {
        if (block_write_sector(lba + (uint32_t)sector,
                               (const uint8_t *)dir + sector * BLOCK_SECTOR_SIZE) != 0) {
            return -1;
        }
    }
    return 0;
}

static int read_metadata(uint32_t sb_lba, uint32_t directory_lba,
                         struct v3_superblock *sb, struct v3_directory *dir) {
    if (block_read_sector(sb_lba, sb) != 0) {
        return -1;
    }
    for (size_t index = 0; index < sizeof(v3_magic); ++index) {
        if (sb->magic[index] != v3_magic[index]) {
            return 0;
        }
    }
    if (read_directory(directory_lba, dir) != 0 || !valid_superblock(sb) ||
        validate_directory(sb, dir) != 0 ||
        sb->directory_checksum != v3_crc32(dir, sizeof(*dir))) {
        return -1;
    }
    return 1;
}

static uint32_t journal_header_crc(const struct v3_journal_header *value) {
    return v3_crc32(value, 28);
}

static int valid_journal_header(const struct v3_journal_header *value) {
    for (size_t index = 0; index < sizeof(v3_journal_magic); ++index) {
        if (value->magic[index] != v3_journal_magic[index]) {
            return 0;
        }
    }
    return value->version == 1 && value->committed == V3_JOURNAL_COMMITTED &&
           value->sequence != 0 && value->checksum == journal_header_crc(value);
}

static uint32_t journal_lba(int slot, int part) {
    return V3_JOURNAL_START + (uint32_t)slot * V3_JOURNAL_SLOT_SECTORS + (uint32_t)part;
}

static int read_journal_slot(int slot, struct v3_journal_header *header,
                             struct v3_superblock *sb, struct v3_directory *dir) {
    uint32_t lba = journal_lba(slot, 0);
    if (block_read_sector(lba, header) != 0) {
        return -1;
    }
    if (!valid_journal_header(header)) {
        return 0;
    }
    if (block_read_sector(lba + 1, sb) != 0 || read_directory(lba + 2, dir) != 0) {
        return -1;
    }
    if (header->superblock_checksum != v3_crc32(sb, sizeof(*sb)) ||
        header->directory_checksum != v3_crc32(dir, sizeof(*dir)) ||
        header->sequence != sb->sequence || !valid_superblock(sb) ||
        validate_directory(sb, dir) != 0 ||
        sb->directory_checksum != v3_crc32(dir, sizeof(*dir))) {
        return 0;
    }
    return 1;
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

static int write_journal_slot(int slot, const struct v3_superblock *sb,
                              const struct v3_directory *dir) {
    struct v3_journal_header header;
    uint32_t lba = journal_lba(slot, 0);
    journal_valid[slot] = 0;
    journal_ready = journal_valid[0] || journal_valid[1];
    memset(&header, 0, sizeof(header));
    memcpy(header.magic, v3_journal_magic, sizeof(header.magic));
    header.version = 1;
    header.sequence = sb->sequence;
    header.superblock_checksum = v3_crc32(sb, sizeof(*sb));
    header.directory_checksum = v3_crc32(dir, sizeof(*dir));
    header.checksum = journal_header_crc(&header);
    if (block_write_sector(lba, &header) != 0 || block_write_sector(lba + 1, sb) != 0 ||
        write_directory(lba + 2, dir) != 0) {
        return -1;
    }
    header.committed = V3_JOURNAL_COMMITTED;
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
    update_checksums();
    if (journal_ready && (journal_valid[0] || journal_valid[1])) {
        int slot = choose_journal_slot();
        if (slot < 0 || write_journal_slot(slot, &superblock, &directory) != 0) {
            return -1;
        }
        if (backup_ready) {
            (void)write_directory(V3_BACKUP_DIR_LBA, &directory);
            (void)block_write_sector(V3_BACKUP_SB_LBA, &superblock);
        }
        (void)write_directory(1, &directory);
        (void)block_write_sector(0, &superblock);
        return 0;
    }
    if (backup_ready) {
        if (write_directory(V3_BACKUP_DIR_LBA, &directory) != 0 ||
            block_write_sector(V3_BACKUP_SB_LBA, &superblock) != 0) {
            return -1;
        }
        if (write_directory(1, &directory) != 0) {
            return -1;
        }
        return block_write_sector(0, &superblock);
    }
    if (write_directory(1, &directory) != 0) {
        return -1;
    }
    return block_write_sector(0, &superblock);
}

static int load_files(void) {
    if (validate_directory(&superblock, &directory) != 0) {
        return -1;
    }
    ramfs_clear();
    if (ramfs_import_root_mode((uint16_t)superblock.root_mode) != 0) {
        return -1;
    }
    for (int depth = 1; depth < V3_PATH_MAX; ++depth) {
        for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
            const struct v3_entry *entry = &directory.entries[index];
            if ((entry->flags & V3_ENTRY_USED) == 0 ||
                (entry->flags & V3_ENTRY_DIRECTORY) == 0 || path_depth(entry->path) != depth) {
                continue;
            }
            if (ramfs_import_directory(entry->path, entry->owner_uid, entry->owner_gid,
                                       (uint16_t)entry->mode) != 0) {
                return -1;
            }
        }
    }
    for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
        const struct v3_entry *entry = &directory.entries[index];
        if ((entry->flags & V3_ENTRY_USED) == 0 || (entry->flags & V3_ENTRY_DIRECTORY) != 0) {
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
        int result = ramfs_import_file(entry->path, data, entry->size, entry->owner_uid,
                                       entry->owner_gid, (uint16_t)entry->mode);
        if (data != 0) {
            kfree(data);
        }
        if (result != 0) {
            return -1;
        }
    }
    return 0;
}

void diskfs_v3_reset(void) {
    active = 0;
    block_ready = 0;
    backup_ready = 0;
    journal_ready = 0;
    journal_valid[0] = 0;
    journal_valid[1] = 0;
}

int diskfs_v3_invalidate(void) {
    uint32_t sector_total = block_sector_count();
    if (sector_total == 0) {
        return -1;
    }
    memset(sector_buffer, 0, sizeof(sector_buffer));
    if (sector_total > V3_BACKUP_SB_LBA &&
        block_write_sector(V3_BACKUP_SB_LBA, sector_buffer) != 0) {
        return -1;
    }
    if (sector_total >= V3_MIN_SECTORS) {
        for (size_t slot = 0; slot < V3_JOURNAL_SLOTS; ++slot) {
            if (block_write_sector(journal_lba((int)slot, 0), sector_buffer) != 0 ||
                block_write_sector(journal_lba((int)slot, 1), sector_buffer) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

static int probe_superblock(uint32_t lba) {
    struct v3_superblock probe;
    if (block_read_sector(lba, &probe) != 0) {
        return 0;
    }
    for (size_t index = 0; index < sizeof(v3_magic); ++index) {
        if (probe.magic[index] != v3_magic[index]) {
            return 0;
        }
    }
    return probe.version == V3_VERSION;
}

int diskfs_v3_probe(void) {
    uint32_t sector_total = block_sector_count();
    if (sector_total == 0) {
        return 0;
    }
    struct v3_superblock primary;
    if (block_read_sector(0, &primary) == 0) {
        size_t index = 0;
        while (index < sizeof(v3_magic) && primary.magic[index] == v3_magic[index]) {
            ++index;
        }
        if (index == sizeof(v3_magic) &&
            (primary.version == 1 || primary.version == 2)) {
            return 0;
        }
    }
    if (probe_superblock(0) || (sector_total > V3_BACKUP_SB_LBA && probe_superblock(V3_BACKUP_SB_LBA))) {
        return 1;
    }
    return sector_total >= V3_MIN_SECTORS &&
           (probe_superblock(journal_lba(0, 1)) || probe_superblock(journal_lba(1, 1)));
}

int diskfs_v3_init(void) {
    diskfs_v3_reset();
    block_ready = 1;
    uint32_t sector_total = block_sector_count();
    if (sector_total < V3_MIN_SECTORS) {
        return -1;
    }
    backup_ready = 1;
    int primary = read_metadata(0, 1, &superblock, &directory);
    int backup = read_metadata(V3_BACKUP_SB_LBA, V3_BACKUP_DIR_LBA,
                               &backup_superblock, &backup_directory);
    int have_metadata = primary == 1 || backup == 1;
    if (backup == 1 && (primary != 1 || backup_superblock.sequence > superblock.sequence)) {
        superblock = backup_superblock;
        directory = backup_directory;
    }
    int have_journal = 0;
    for (size_t slot = 0; slot < V3_JOURNAL_SLOTS; ++slot) {
        int status = read_journal_slot((int)slot, &journal_headers[slot],
                                       &journal_superblocks[slot], &journal_directories[slot]);
        if (status == 1) {
            journal_valid[slot] = 1;
            have_journal = 1;
        }
    }
    if (have_journal) {
        journal_ready = 1;
        for (size_t slot = 0; slot < V3_JOURNAL_SLOTS; ++slot) {
            if (journal_valid[slot] &&
                (!have_metadata || journal_superblocks[slot].sequence >= superblock.sequence)) {
                superblock = journal_superblocks[slot];
                directory = journal_directories[slot];
                have_metadata = 1;
            }
        }
    }
    if (!have_metadata) {
        return -1;
    }
    active = 1;
    if (load_files() != 0) {
        active = 0;
        return -1;
    }
    return 1;
}

int diskfs_v3_format(void) {
    if (block_sector_count() < V3_MIN_SECTORS) {
        return -1;
    }
    diskfs_v3_reset();
    block_ready = 1;
    backup_ready = 1;
    memset(sector_buffer, 0, sizeof(sector_buffer));
    if (block_write_sector(journal_lba(0, 0), sector_buffer) != 0 ||
        block_write_sector(journal_lba(1, 0), sector_buffer) != 0) {
        return -1;
    }
    memset(&superblock, 0, sizeof(superblock));
    memcpy(superblock.magic, v3_magic, sizeof(superblock.magic));
    superblock.version = V3_VERSION;
    superblock.entry_count = 0;
    superblock.max_files = V3_MAX_FILES;
    superblock.data_start = V3_DATA_START;
    superblock.sectors_per_file = V3_FILE_SECTORS;
    superblock.sequence = 1;
    superblock.root_mode = 0775;
    memset(&directory, 0, sizeof(directory));
    update_checksums();
    if (write_directory(V3_BACKUP_DIR_LBA, &directory) != 0 ||
        block_write_sector(V3_BACKUP_SB_LBA, &superblock) != 0 ||
        write_directory(1, &directory) != 0 || block_write_sector(0, &superblock) != 0) {
        return -1;
    }
    if (write_journal_slot(0, &superblock, &directory) != 0) {
        return -1;
    }
    active = 1;
    ramfs_clear();
    return 0;
}

static struct v3_entry *find_entry(const char *path) {
    for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
        if ((directory.entries[index].flags & V3_ENTRY_USED) != 0 &&
            strcmp(directory.entries[index].path, path) == 0) {
            return &directory.entries[index];
        }
    }
    return 0;
}

static int allocate_record(size_t *index) {
    for (size_t candidate = 0; candidate < V3_MAX_ENTRIES; ++candidate) {
        if (directory.entries[candidate].flags == 0) {
            *index = candidate;
            return 0;
        }
    }
    return -1;
}

static int allocate_slot(uint32_t *slot) {
    for (uint32_t candidate = 0; candidate < V3_MAX_FILES; ++candidate) {
        int used = 0;
        for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
            const struct v3_entry *entry = &directory.entries[index];
            if ((entry->flags & V3_ENTRY_USED) == 0 ||
                (entry->flags & V3_ENTRY_DIRECTORY) != 0) {
                continue;
            }
            uint32_t current_slot;
            int second;
            if (entry_slot(entry, &current_slot, &second) == 0 && current_slot == candidate) {
                used = 1;
                break;
            }
        }
        if (!used) {
            *slot = candidate;
            return 0;
        }
    }
    return -1;
}

static const char *base_name(const char *path) {
    const char *name = path;
    for (const char *cursor = path; *cursor != '\0'; ++cursor) {
        if (*cursor == '/') {
            name = cursor + 1;
        }
    }
    return name;
}

static int canonical_path(const char *path, char output[V3_PATH_MAX]) {
    if (!active || path == 0) {
        return -1;
    }
    return ramfs_canonical_path(path, output, V3_PATH_MAX);
}

static int write_data_slots(uint32_t first_sector, const void *data, size_t size) {
    for (size_t sector = 0; sector < V3_FILE_SECTORS; ++sector) {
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

int diskfs_v3_save_file(const char *path, const void *data, size_t size) {
    char canonical[V3_PATH_MAX];
    if (!active || size > 2048 || (size > 0 && data == 0) ||
        canonical_path(path, canonical) != 0) {
        return -1;
    }
    struct v3_entry *entry = find_entry(canonical);
    if (entry != 0 && (entry->flags & V3_ENTRY_DIRECTORY) != 0) {
        return -1;
    }
    struct v3_superblock previous_superblock = superblock;
    struct v3_directory previous_directory = directory;
    size_t index = 0;
    uint32_t slot = 0;
    int second = 0;
    if (entry == 0) {
        if (allocate_record(&index) != 0 || allocate_slot(&slot) != 0 ||
            superblock.entry_count >= V3_MAX_ENTRIES) {
            return -1;
        }
    } else {
        index = (size_t)(entry - directory.entries);
        if (entry_slot(entry, &slot, &second) != 0) {
            return -1;
        }
        second = !second;
    }
    struct v3_entry updated;
    memset(&updated, 0, sizeof(updated));
    if (entry != 0) {
        updated = *entry;
    } else {
        updated.owner_uid = accounts_current_uid();
        updated.owner_gid = accounts_current_gid();
        updated.mode = 0644;
    }
    memcpy(updated.path, canonical, strlen(canonical) + 1);
    const char *name = base_name(canonical);
    memcpy(updated.name, name, strlen(name) + 1);
    updated.first_sector = second ? V3_SECOND_DATA_START + slot * V3_FILE_SECTORS :
                                   V3_DATA_START + slot * V3_FILE_SECTORS;
    updated.sector_count = V3_FILE_SECTORS;
    updated.size = (uint32_t)size;
    updated.flags = V3_ENTRY_USED | (second ? V3_ENTRY_SECOND_SLOT : 0);
    updated.reserved = 0;
    if (write_data_slots(updated.first_sector, data, size) != 0) {
        return -1;
    }
    if (entry == 0) {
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

int diskfs_v3_delete_file(const char *path) {
    char canonical[V3_PATH_MAX];
    if (canonical_path(path, canonical) != 0) {
        return -1;
    }
    struct v3_entry *entry = find_entry(canonical);
    if (entry == 0 || (entry->flags & V3_ENTRY_DIRECTORY) != 0) {
        return -1;
    }
    struct v3_superblock previous_superblock = superblock;
    struct v3_directory previous_directory = directory;
    memset(entry, 0, sizeof(*entry));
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

int diskfs_v3_make_directory(const char *path) {
    char canonical[V3_PATH_MAX];
    if (canonical_path(path, canonical) != 0 || find_entry(canonical) != 0) {
        return -1;
    }
    uint32_t directory_count = 0;
    for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
        if ((directory.entries[index].flags & V3_ENTRY_USED) != 0 &&
            (directory.entries[index].flags & V3_ENTRY_DIRECTORY) != 0) {
            ++directory_count;
        }
    }
    if (directory_count >= V3_MAX_DIRS) {
        return -1;
    }
    size_t index;
    if (allocate_record(&index) != 0 || superblock.entry_count >= V3_MAX_ENTRIES) {
        return -1;
    }
    struct v3_superblock previous_superblock = superblock;
    struct v3_directory previous_directory = directory;
    struct v3_entry *entry = &directory.entries[index];
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->path, canonical, strlen(canonical) + 1);
    const char *name = base_name(canonical);
    memcpy(entry->name, name, strlen(name) + 1);
    entry->flags = V3_ENTRY_USED | V3_ENTRY_DIRECTORY;
    entry->owner_uid = accounts_current_uid();
    entry->owner_gid = accounts_current_gid();
    entry->mode = 0755;
    ++superblock.entry_count;
    if (sync_metadata() != 0) {
        superblock = previous_superblock;
        directory = previous_directory;
        return -1;
    }
    return 0;
}

int diskfs_v3_remove_directory(const char *path) {
    char canonical[V3_PATH_MAX];
    if (canonical_path(path, canonical) != 0) {
        return -1;
    }
    struct v3_entry *entry = find_entry(canonical);
    if (entry == 0 || (entry->flags & V3_ENTRY_DIRECTORY) == 0) {
        return -1;
    }
    for (size_t index = 0; index < V3_MAX_ENTRIES; ++index) {
        if (&directory.entries[index] == entry ||
            (directory.entries[index].flags & V3_ENTRY_USED) == 0) {
            continue;
        }
        char parent[V3_PATH_MAX];
        get_parent_path(directory.entries[index].path, parent);
        if (strcmp(parent, canonical) == 0) {
            return -1;
        }
    }
    struct v3_superblock previous_superblock = superblock;
    struct v3_directory previous_directory = directory;
    memset(entry, 0, sizeof(*entry));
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

int diskfs_v3_set_mode(const char *path, uint16_t mode) {
    char canonical[V3_PATH_MAX];
    if (mode > 0777 || canonical_path(path, canonical) != 0) {
        return -1;
    }
    struct v3_superblock previous_superblock = superblock;
    struct v3_directory previous_directory = directory;
    if (strcmp(canonical, "/") == 0) {
        superblock.root_mode = mode;
    } else {
        struct v3_entry *entry = find_entry(canonical);
        if (entry == 0) {
            return -1;
        }
        entry->mode = mode;
    }
    if (sync_metadata() != 0) {
        superblock = previous_superblock;
        directory = previous_directory;
        return -1;
    }
    return 0;
}

struct v3_fsck_copy {
    int status;
    struct v3_superblock sb;
    struct v3_directory dir;
};

static struct v3_fsck_copy fsck_copies[2 + V3_JOURNAL_SLOTS];
static struct v3_journal_header fsck_journal_headers[V3_JOURNAL_SLOTS];
static struct v3_superblock fsck_best_superblock;
static struct v3_directory fsck_best_directory;

static int fsck_state_different(const struct v3_fsck_copy *left,
                                const struct v3_fsck_copy *right) {
    return v3_crc32(&left->sb, sizeof(left->sb)) !=
           v3_crc32(&right->sb, sizeof(right->sb)) ||
           v3_crc32(&left->dir, sizeof(left->dir)) !=
           v3_crc32(&right->dir, sizeof(right->dir));
}

int diskfs_v3_fsck(int repair) {
    if (!block_ready) {
        if (block_sector_count() == 0) {
            return DISKFS_FSCK_ERROR;
        }
        block_ready = 1;
    }
    uint32_t sector_total = block_sector_count();
    if (sector_total < V3_MIN_SECTORS) {
        return DISKFS_FSCK_ERROR;
    }
    for (size_t index = 0; index < 2 + V3_JOURNAL_SLOTS; ++index) {
        fsck_copies[index].status = 0;
    }
    fsck_copies[0].status = read_metadata(0, 1, &fsck_copies[0].sb, &fsck_copies[0].dir);
    fsck_copies[1].status = read_metadata(V3_BACKUP_SB_LBA, V3_BACKUP_DIR_LBA,
                                          &fsck_copies[1].sb, &fsck_copies[1].dir);
    for (size_t slot = 0; slot < V3_JOURNAL_SLOTS; ++slot) {
        fsck_copies[2 + slot].status = read_journal_slot(
            (int)slot, &fsck_journal_headers[slot], &fsck_copies[2 + slot].sb,
            &fsck_copies[2 + slot].dir);
    }
    int valid_count = 0;
    int metadata_count = 0;
    int have_best = 0;
    uint32_t newest_metadata = 0;
    uint32_t newest_journal = 0;
    for (size_t index = 0; index < 2 + V3_JOURNAL_SLOTS; ++index) {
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
        } else if (sequence > newest_journal) {
            newest_journal = sequence;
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
    if (fsck_copies[0].status != 1 || fsck_copies[1].status != 1 ||
        newest_journal > newest_metadata || metadata_count == 0) {
        errors = 1;
    }
    for (size_t index = 2; index < 2 + V3_JOURNAL_SLOTS; ++index) {
        if (fsck_copies[index].status == -1) {
            errors = 1;
        }
    }
    for (size_t left = 0; left < 2 + V3_JOURNAL_SLOTS; ++left) {
        if (fsck_copies[left].status != 1) {
            continue;
        }
        for (size_t right = left + 1; right < 2 + V3_JOURNAL_SLOTS; ++right) {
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
    if (!repair || fsck_best_superblock.version != V3_VERSION) {
        return repair ? DISKFS_FSCK_ERROR : DISKFS_FSCK_ERRORS;
    }
    if (write_directory(V3_BACKUP_DIR_LBA, &fsck_best_directory) != 0 ||
        block_write_sector(V3_BACKUP_SB_LBA, &fsck_best_superblock) != 0 ||
        write_directory(1, &fsck_best_directory) != 0 ||
        block_write_sector(0, &fsck_best_superblock) != 0) {
        return DISKFS_FSCK_ERROR;
    }
    return DISKFS_FSCK_REPAIRED;
}

int diskfs_v3_is_active(void) {
    return active;
}
