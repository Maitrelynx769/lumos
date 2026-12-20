#include "block.h"
#include "ahci.h"
#include "ata.h"

static int initialized;
static int use_ahci;

int block_init(void) {
    initialized = 0;
    use_ahci = 0;
    if (ahci_init() == 0) {
        use_ahci = 1;
        initialized = 1;
        return 0;
    }
    if (ata_init() == 0) {
        initialized = 1;
        return 0;
    }
    return -1;
}

int block_read_sector(uint32_t lba, void *buffer) {
    if (!initialized) {
        return -1;
    }
    return use_ahci ? ahci_read_sector(lba, buffer) : ata_read_sector(lba, buffer);
}

int block_write_sector(uint32_t lba, const void *buffer) {
    if (!initialized) {
        return -1;
    }
    return use_ahci ? ahci_write_sector(lba, buffer) : ata_write_sector(lba, buffer);
}

uint32_t block_sector_count(void) {
    if (!initialized) {
        return 0;
    }
    return use_ahci ? ahci_sector_count() : ata_sector_count();
}

const char *block_backend_name(void) {
    if (!initialized) {
        return "none";
    }
    return use_ahci ? "ahci" : "ata-pio";
}
