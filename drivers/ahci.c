#include "ahci.h"
#include "ports.h"
#include "../kernel/libc.h"
#include <stddef.h>

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA 0xCFC
#define PCI_COMMAND_MEMORY 0x0002
#define PCI_COMMAND_MASTER 0x0004

#define AHCI_CAP 0x00
#define AHCI_GHC 0x04
#define AHCI_PI 0x0C
#define AHCI_GHC_AE (1U << 31)

#define AHCI_PORT_CLB 0x00
#define AHCI_PORT_CLBU 0x04
#define AHCI_PORT_FB 0x08
#define AHCI_PORT_FBU 0x0C
#define AHCI_PORT_IS 0x10
#define AHCI_PORT_IE 0x14
#define AHCI_PORT_CMD 0x18
#define AHCI_PORT_TFD 0x20
#define AHCI_PORT_SSTS 0x28
#define AHCI_PORT_SERR 0x30
#define AHCI_PORT_SACT 0x34
#define AHCI_PORT_CI 0x38

#define AHCI_PORT_CMD_ST (1U << 0)
#define AHCI_PORT_CMD_FRE (1U << 4)
#define AHCI_PORT_CMD_FR (1U << 14)
#define AHCI_PORT_CMD_CR (1U << 15)
#define AHCI_PORT_CMD_ICC_ACTIVE (1U << 28)
#define AHCI_PORT_IS_TFES (1U << 30)
#define AHCI_PORT_TFD_ERR 0x01
#define AHCI_PORT_TFD_DRQ 0x08
#define AHCI_PORT_TFD_BSY 0x80

#define ATA_CMD_READ_DMA_EXT 0x25
#define ATA_CMD_WRITE_DMA_EXT 0x35
#define ATA_CMD_IDENTIFY 0xEC
#define ATA_CMD_FLUSH_CACHE_EXT 0xEA

#define AHCI_TIMEOUT 10000000U
#define AHCI_SECTOR_SIZE 512
#define AHCI_MAX_LBA28 0xFFFFFFFFULL

struct ahci_command_header {
    uint16_t flags;
    uint16_t prdtl;
    uint32_t prdbc;
    uint32_t ctba;
    uint32_t ctbau;
    uint32_t reserved[4];
};

struct ahci_prdt_entry {
    uint32_t dba;
    uint32_t dbau;
    uint32_t reserved;
    uint32_t dbc;
};

struct ahci_command_table {
    uint8_t cfis[64];
    uint8_t acmd[16];
    uint8_t reserved[48];
    struct ahci_prdt_entry prdt[1];
};

_Static_assert(sizeof(struct ahci_command_header) == 32, "invalid AHCI command header");
_Static_assert(offsetof(struct ahci_command_table, prdt) == 128, "invalid AHCI PRDT offset");

static struct ahci_command_header command_list[32] __attribute__((aligned(1024)));
static uint8_t received_fis[256] __attribute__((aligned(256)));
static uint8_t command_table_storage[256] __attribute__((aligned(128)));
static uint8_t data_buffer[AHCI_SECTOR_SIZE] __attribute__((aligned(128)));
static volatile uint8_t *hba;
static uint32_t active_port;
static uint64_t sector_count;
static int ready;

static uint32_t mmio_read(uint32_t offset) {
    return *(volatile uint32_t *)(hba + offset);
}

static void mmio_write(uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(hba + offset) = value;
}

static uint32_t port_offset(uint32_t port, uint32_t offset) {
    return 0x100 + port * 0x80 + offset;
}

static uint32_t port_read(uint32_t port, uint32_t offset) {
    return mmio_read(port_offset(port, offset));
}

static void port_write(uint32_t port, uint32_t offset, uint32_t value) {
    mmio_write(port_offset(port, offset), value);
}

static void dma_barrier(void) {
    __asm__ volatile("" : : : "memory");
}

static int pci_read32(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg,
                      uint32_t *value) {
    if (bus > 255 || slot > 31 || function > 7 || reg > 0xFC || (reg & 3) != 0 || value == 0) {
        return -1;
    }
    uint32_t address = 0x80000000U | (bus << 16) | (slot << 11) | (function << 8) | reg;
    outl(PCI_CONFIG_ADDRESS, address);
    *value = inl(PCI_CONFIG_DATA);
    return 0;
}

static int pci_write32(uint32_t bus, uint32_t slot, uint32_t function, uint32_t reg,
                       uint32_t value) {
    if (bus > 255 || slot > 31 || function > 7 || reg > 0xFC || (reg & 3) != 0) {
        return -1;
    }
    uint32_t address = 0x80000000U | (bus << 16) | (slot << 11) | (function << 8) | reg;
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
    return 0;
}

static int dma_low_address(const void *pointer, uint32_t *address) {
    uint64_t value = (uint64_t)(uintptr_t)pointer;
    if (value == 0 || value >= 0x100000000ULL || address == 0) {
        return -1;
    }
    *address = (uint32_t)value;
    return 0;
}

static int stop_port(uint32_t port) {
    uint32_t command = port_read(port, AHCI_PORT_CMD);
    port_write(port, AHCI_PORT_CMD, command & ~AHCI_PORT_CMD_ST);
    int stopped = 0;
    for (uint32_t attempt = 0; attempt < AHCI_TIMEOUT; ++attempt) {
        if ((port_read(port, AHCI_PORT_CMD) & AHCI_PORT_CMD_CR) == 0) {
            stopped = 1;
            break;
        }
    }
    if (!stopped) {
        return -1;
    }
    command = port_read(port, AHCI_PORT_CMD);
    port_write(port, AHCI_PORT_CMD, command & ~AHCI_PORT_CMD_FRE);
    stopped = 0;
    for (uint32_t attempt = 0; attempt < AHCI_TIMEOUT; ++attempt) {
        if ((port_read(port, AHCI_PORT_CMD) & AHCI_PORT_CMD_FR) == 0) {
            stopped = 1;
            break;
        }
    }
    return stopped ? 0 : -1;
}

static int setup_port(uint32_t port) {
    uint32_t command_list_address;
    uint32_t fis_address;
    if (stop_port(port) != 0 || dma_low_address(command_list, &command_list_address) != 0 ||
        dma_low_address(received_fis, &fis_address) != 0) {
        return -1;
    }
    port_write(port, AHCI_PORT_CLB, command_list_address);
    port_write(port, AHCI_PORT_CLBU, 0);
    port_write(port, AHCI_PORT_FB, fis_address);
    port_write(port, AHCI_PORT_FBU, 0);
    port_write(port, AHCI_PORT_SERR, 0xFFFFFFFFU);
    port_write(port, AHCI_PORT_IS, 0xFFFFFFFFU);
    port_write(port, AHCI_PORT_IE, 0);
    port_write(port, AHCI_PORT_SACT, 0);
    uint32_t command = port_read(port, AHCI_PORT_CMD);
    command |= AHCI_PORT_CMD_FRE | AHCI_PORT_CMD_ICC_ACTIVE;
    port_write(port, AHCI_PORT_CMD, command);
    int running = 0;
    for (uint32_t attempt = 0; attempt < AHCI_TIMEOUT; ++attempt) {
        if ((port_read(port, AHCI_PORT_CMD) & AHCI_PORT_CMD_FR) != 0) {
            running = 1;
            break;
        }
    }
    if (!running) {
        return -1;
    }
    port_write(port, AHCI_PORT_CMD, port_read(port, AHCI_PORT_CMD) | AHCI_PORT_CMD_ST);
    running = 0;
    for (uint32_t attempt = 0; attempt < AHCI_TIMEOUT; ++attempt) {
        if ((port_read(port, AHCI_PORT_CMD) & AHCI_PORT_CMD_CR) != 0) {
            running = 1;
            break;
        }
    }
    return running ? 0 : -1;
}

static int wait_not_busy(uint32_t port) {
    for (uint32_t attempt = 0; attempt < AHCI_TIMEOUT; ++attempt) {
        uint32_t tfd = port_read(port, AHCI_PORT_TFD);
        if ((tfd & (AHCI_PORT_TFD_BSY | AHCI_PORT_TFD_DRQ)) == 0) {
            return (tfd & AHCI_PORT_TFD_ERR) == 0 ? 0 : -1;
        }
    }
    return -1;
}

static int execute_command(uint32_t port, uint8_t command, uint64_t lba, int write,
                           int with_data, uint8_t count) {
    if (wait_not_busy(port) != 0 || (port_read(port, AHCI_PORT_CI) & 1U) != 0) {
        return -1;
    }
    uint32_t table_address;
    uint32_t buffer_address = 0;
    if (dma_low_address(command_table_storage, &table_address) != 0 ||
        (with_data && dma_low_address(data_buffer, &buffer_address) != 0)) {
        return -1;
    }
    memset(&command_list[0], 0, sizeof(command_list[0]));
    memset(command_table_storage, 0, sizeof(command_table_storage));
    command_list[0].flags = (uint16_t)(5U | (write ? (1U << 6) : 0));
    command_list[0].prdtl = with_data ? 1 : 0;
    command_list[0].ctba = table_address;
    command_list[0].ctbau = 0;
    struct ahci_command_table *table = (struct ahci_command_table *)command_table_storage;
    table->cfis[0] = 0x27;
    table->cfis[1] = 0x80;
    table->cfis[2] = command;
    table->cfis[4] = (uint8_t)lba;
    table->cfis[5] = (uint8_t)(lba >> 8);
    table->cfis[6] = (uint8_t)(lba >> 16);
    table->cfis[7] = command == ATA_CMD_IDENTIFY ? 0 : 0x40;
    table->cfis[8] = (uint8_t)(lba >> 24);
    table->cfis[9] = (uint8_t)(lba >> 32);
    table->cfis[10] = (uint8_t)(lba >> 40);
    table->cfis[12] = count;
    table->cfis[13] = 0;
    if (with_data) {
        table->prdt[0].dba = buffer_address;
        table->prdt[0].dbau = 0;
        table->prdt[0].dbc = AHCI_SECTOR_SIZE - 1;
    }
    port_write(port, AHCI_PORT_IS, 0xFFFFFFFFU);
    port_write(port, AHCI_PORT_SERR, 0xFFFFFFFFU);
    port_write(port, AHCI_PORT_SACT, 0);
    dma_barrier();
    port_write(port, AHCI_PORT_CI, 1);
    for (uint32_t attempt = 0; attempt < AHCI_TIMEOUT; ++attempt) {
        uint32_t interrupt_status = port_read(port, AHCI_PORT_IS);
        if ((interrupt_status & AHCI_PORT_IS_TFES) != 0) {
            return -1;
        }
        if ((port_read(port, AHCI_PORT_CI) & 1U) == 0) {
            if ((port_read(port, AHCI_PORT_IS) & AHCI_PORT_IS_TFES) != 0 ||
                (port_read(port, AHCI_PORT_TFD) & AHCI_PORT_TFD_ERR) != 0) {
                return -1;
            }
            dma_barrier();
            return 0;
        }
    }
    return -1;
}

static int identify(uint32_t port) {
    sector_count = 0;
    if (execute_command(port, ATA_CMD_IDENTIFY, 0, 0, 1, 0) != 0) {
        return -1;
    }
    const uint16_t *words = (const uint16_t *)data_buffer;
    if ((words[49] & (1U << 9)) == 0) {
        return -1;
    }
    if ((words[83] & (1U << 10)) != 0) {
        sector_count = (uint64_t)words[100] | (uint64_t)words[101] << 16 |
                       (uint64_t)words[102] << 32 | (uint64_t)words[103] << 48;
    } else {
        sector_count = (uint64_t)words[60] | (uint64_t)words[61] << 16;
    }
    return sector_count == 0 ? -1 : 0;
}

static int try_controller(uint32_t bus, uint32_t slot, uint32_t function) {
    uint32_t bar;
    uint32_t command_status;
    if (pci_read32(bus, slot, function, 0x24, &bar) != 0 ||
        pci_read32(bus, slot, function, 0x04, &command_status) != 0) {
        return -1;
    }
    uint32_t abar = bar & 0xFFFFFFF0U;
    if (abar == 0 || abar == 0xFFFFFFF0U) {
        return -1;
    }
    command_status = (command_status & 0xFFFFU) | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER;
    if (pci_write32(bus, slot, function, 0x04, command_status) != 0) {
        return -1;
    }
    hba = (volatile uint8_t *)(uintptr_t)abar;
    if (mmio_read(AHCI_CAP) == 0xFFFFFFFFU) {
        hba = 0;
        return -1;
    }
    mmio_write(AHCI_GHC, mmio_read(AHCI_GHC) | AHCI_GHC_AE);
    uint32_t implemented = mmio_read(AHCI_PI);
    for (uint32_t port = 0; port < 32; ++port) {
        if ((implemented & (1U << port)) == 0) {
            continue;
        }
        uint32_t ssts = port_read(port, 0x28);
        if ((ssts & 0x0FU) != 3 || ((ssts >> 8) & 0x0FU) != 1) {
            continue;
        }
        if (setup_port(port) == 0 && identify(port) == 0) {
            active_port = port;
            return 0;
        }
    }
    hba = 0;
    return -1;
}

int ahci_init(void) {
    ready = 0;
    sector_count = 0;
    hba = 0;
    memset(command_list, 0, sizeof(command_list));
    memset(received_fis, 0, sizeof(received_fis));
    for (uint32_t bus = 0; bus < 256; ++bus) {
        for (uint32_t slot = 0; slot < 32; ++slot) {
            uint32_t identity;
            if (pci_read32(bus, slot, 0, 0, &identity) != 0 ||
                (identity & 0xFFFFU) == 0xFFFFU) {
                continue;
            }
            uint32_t header;
            if (pci_read32(bus, slot, 0, 0x0C, &header) != 0) {
                continue;
            }
            uint32_t functions = (header & 0x00800000U) != 0 ? 8 : 1;
            for (uint32_t function = 0; function < functions; ++function) {
                uint32_t class_register;
                if (pci_read32(bus, slot, function, 0x08, &class_register) != 0 ||
                    (class_register & 0xFFFFU) == 0xFFFFU) {
                    continue;
                }
                if (((class_register >> 24) & 0xFFU) != 0x01 ||
                    ((class_register >> 16) & 0xFFU) != 0x06 ||
                    ((class_register >> 8) & 0xFFU) != 0x01) {
                    continue;
                }
                if (try_controller(bus, slot, function) == 0) {
                    ready = 1;
                    return 0;
                }
            }
        }
    }
    return -1;
}

int ahci_read_sector(uint32_t lba, void *buffer) {
    if (!ready || buffer == 0 || (uint64_t)lba >= sector_count ||
        execute_command(active_port, ATA_CMD_READ_DMA_EXT, lba, 0, 1, 1) != 0) {
        return -1;
    }
    memcpy(buffer, data_buffer, AHCI_SECTOR_SIZE);
    return 0;
}

int ahci_write_sector(uint32_t lba, const void *buffer) {
    if (!ready || buffer == 0 || (uint64_t)lba >= sector_count) {
        return -1;
    }
    memcpy(data_buffer, buffer, AHCI_SECTOR_SIZE);
    dma_barrier();
    if (execute_command(active_port, ATA_CMD_WRITE_DMA_EXT, lba, 1, 1, 1) != 0) {
        return -1;
    }
    return execute_command(active_port, ATA_CMD_FLUSH_CACHE_EXT, 0, 0, 0, 0);
}

uint32_t ahci_sector_count(void) {
    if (sector_count > AHCI_MAX_LBA28) {
        return 0xFFFFFFFFU;
    }
    return (uint32_t)sector_count;
}
