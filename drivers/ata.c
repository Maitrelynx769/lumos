#include "ata.h"
#include "ports.h"
#include <stddef.h>

#define ATA_DATA 0x1F0
#define ATA_SECTOR_COUNT 0x1F2
#define ATA_LBA_LOW 0x1F3
#define ATA_LBA_MID 0x1F4
#define ATA_LBA_HIGH 0x1F5
#define ATA_DEVICE 0x1F6
#define ATA_STATUS 0x1F7
#define ATA_COMMAND 0x1F7
#define ATA_ALT_STATUS 0x3F6

#define ATA_STATUS_ERROR 0x01
#define ATA_STATUS_DRQ 0x08
#define ATA_STATUS_FAULT 0x20
#define ATA_STATUS_READY 0x40
#define ATA_STATUS_BUSY 0x80

#define ATA_CMD_READ 0x20
#define ATA_CMD_WRITE 0x30
#define ATA_CMD_IDENTIFY 0xEC
#define ATA_CMD_FLUSH 0xE7

static uint32_t sectors;

static uint8_t status(void) {
    return inb(ATA_ALT_STATUS);
}

static int wait_not_busy(void) {
    for (uint32_t attempt = 0; attempt < 1000000; ++attempt) {
        uint8_t value = status();
        if ((value & ATA_STATUS_BUSY) == 0) {
            if ((value & (ATA_STATUS_ERROR | ATA_STATUS_FAULT)) != 0) {
                return -1;
            }
            return 0;
        }
    }
    return -1;
}

static int wait_data(void) {
    for (uint32_t attempt = 0; attempt < 1000000; ++attempt) {
        uint8_t value = status();
        if ((value & ATA_STATUS_BUSY) == 0) {
            if ((value & (ATA_STATUS_ERROR | ATA_STATUS_FAULT)) != 0) {
                return -1;
            }
            if ((value & ATA_STATUS_DRQ) != 0) {
                return 0;
            }
        }
    }
    return -1;
}

static void select_device(uint32_t lba) {
    outb(ATA_DEVICE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    for (int attempt = 0; attempt < 4; ++attempt) {
        (void)status();
    }
}

static void set_lba(uint32_t lba) {
    outb(ATA_SECTOR_COUNT, 1);
    outb(ATA_LBA_LOW, (uint8_t)lba);
    outb(ATA_LBA_MID, (uint8_t)(lba >> 8));
    outb(ATA_LBA_HIGH, (uint8_t)(lba >> 16));
}

int ata_init(void) {
    sectors = 0;
    if (wait_not_busy() != 0) {
        return -1;
    }
    select_device(0);
    outb(ATA_SECTOR_COUNT, 0);
    outb(ATA_LBA_LOW, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HIGH, 0);
    outb(ATA_COMMAND, ATA_CMD_IDENTIFY);
    uint8_t initial = status();
    if (initial == 0 || initial == 0xFF) {
        return -1;
    }
    if (wait_data() != 0) {
        return -1;
    }
    uint16_t identify[256];
    uint16_t *words = identify;
    for (size_t index = 0; index < 256; ++index) {
        words[index] = inw(ATA_DATA);
    }
    if ((words[49] & (1U << 9)) == 0) {
        return -1;
    }
    uint32_t count = (uint32_t)words[60] | (uint32_t)words[61] << 16;
    if (count == 0) {
        return -1;
    }
    sectors = count;
    return 0;
}

int ata_read_sector(uint32_t lba, void *buffer) {
    if (buffer == 0 || sectors == 0 || lba >= sectors || wait_not_busy() != 0) {
        return -1;
    }
    select_device(lba);
    set_lba(lba);
    outb(ATA_COMMAND, ATA_CMD_READ);
    if (wait_data() != 0) {
        return -1;
    }
    uint16_t *words = buffer;
    for (size_t index = 0; index < ATA_SECTOR_SIZE / 2; ++index) {
        words[index] = inw(ATA_DATA);
    }
    return wait_not_busy();
}

int ata_write_sector(uint32_t lba, const void *buffer) {
    if (buffer == 0 || sectors == 0 || lba >= sectors || wait_not_busy() != 0) {
        return -1;
    }
    select_device(lba);
    set_lba(lba);
    outb(ATA_COMMAND, ATA_CMD_WRITE);
    if (wait_data() != 0) {
        return -1;
    }
    const uint16_t *words = buffer;
    for (size_t index = 0; index < ATA_SECTOR_SIZE / 2; ++index) {
        outw(ATA_DATA, words[index]);
    }
    if (wait_not_busy() != 0) {
        return -1;
    }
    outb(ATA_COMMAND, ATA_CMD_FLUSH);
    return wait_not_busy();
}

uint32_t ata_sector_count(void) {
    return sectors;
}
