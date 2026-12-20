#include "block.h"
#include "ahci.h"
#include "ata.h"
#include "nvme.h"

#define BACKEND_NONE 0
#define BACKEND_AHCI 1
#define BACKEND_NVME 2
#define BACKEND_ATA 3

static int initialized;
static int backend;

int block_init(void) {
    initialized = 0;
    backend = BACKEND_NONE;
    if (ahci_init() == 0) {
        backend = BACKEND_AHCI;
        initialized = 1;
        return 0;
    }
    if (nvme_init() == 0) {
        backend = BACKEND_NVME;
        initialized = 1;
        return 0;
    }
    if (ata_init() == 0) {
        backend = BACKEND_ATA;
        initialized = 1;
        return 0;
    }
    return -1;
}

int block_init_nvme(void) {
    initialized = 0;
    backend = BACKEND_NONE;
    if (nvme_init() != 0) {
        return -1;
    }
    backend = BACKEND_NVME;
    initialized = 1;
    return 0;
}

int block_read_sector(uint32_t lba, void *buffer) {
    if (!initialized) {
        return -1;
    }
    if (backend == BACKEND_AHCI) {
        return ahci_read_sector(lba, buffer);
    }
    if (backend == BACKEND_NVME) {
        return nvme_read_sector(lba, buffer);
    }
    return ata_read_sector(lba, buffer);
}

int block_write_sector(uint32_t lba, const void *buffer) {
    if (!initialized) {
        return -1;
    }
    if (backend == BACKEND_AHCI) {
        return ahci_write_sector(lba, buffer);
    }
    if (backend == BACKEND_NVME) {
        return nvme_write_sector(lba, buffer);
    }
    return ata_write_sector(lba, buffer);
}

uint32_t block_sector_count(void) {
    if (!initialized) {
        return 0;
    }
    if (backend == BACKEND_AHCI) {
        return ahci_sector_count();
    }
    if (backend == BACKEND_NVME) {
        return nvme_sector_count();
    }
    return ata_sector_count();
}

const char *block_backend_name(void) {
    if (!initialized) {
        return "none";
    }
    if (backend == BACKEND_AHCI) {
        return "ahci";
    }
    if (backend == BACKEND_NVME) {
        return "nvme";
    }
    return "ata-pio";
}
