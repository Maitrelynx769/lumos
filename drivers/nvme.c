#include "nvme.h"
#include "ports.h"
#include "../kernel/libc.h"
#include <stddef.h>

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA 0xCFC
#define PCI_COMMAND_MEMORY 0x0002
#define PCI_COMMAND_MASTER 0x0004

#define NVME_CAP 0x00
#define NVME_CC 0x14
#define NVME_CSTS 0x1C
#define NVME_AQA 0x24
#define NVME_ASQ 0x28
#define NVME_ACQ 0x30
#define NVME_DOORBELL_BASE 0x1000
#define NVME_CC_EN (1U << 0)
#define NVME_CC_IOSQES_64 (6U << 16)
#define NVME_CC_IOCQES_16 (4U << 20)
#define NVME_CSTS_RDY (1U << 0)
#define NVME_QUEUE_ENTRIES 16
#define NVME_TIMEOUT 10000000U
#define NVME_SECTOR_SIZE 512
#define NVME_WRITE_FUA (1U << 30)
#define NVME_DATA_SIZE 4096
#define NVME_LOW_MEMORY_LIMIT 0x100000000ULL
#define NVME_MAX_NAMESPACES 16

struct nvme_command {
    uint8_t opcode;
    uint8_t flags;
    uint16_t cid;
    uint32_t nsid;
    uint32_t cdw2;
    uint32_t cdw3;
    uint32_t cdw4;
    uint32_t cdw5;
    uint64_t prp1;
    uint64_t prp2;
    uint32_t cdw10;
    uint32_t cdw11;
    uint32_t cdw12;
    uint32_t cdw13;
    uint32_t cdw14;
    uint32_t cdw15;
};

struct nvme_completion {
    uint32_t result;
    uint32_t reserved;
    uint16_t sq_head;
    uint16_t sq_id;
    uint16_t cid;
    uint16_t status;
};

_Static_assert(sizeof(struct nvme_command) == 64, "invalid NVMe command size");
_Static_assert(sizeof(struct nvme_completion) == 16, "invalid NVMe completion size");

struct nvme_queue {
    volatile struct nvme_command *sq;
    volatile struct nvme_completion *cq;
    uint16_t sq_tail;
    uint16_t cq_head;
    uint16_t next_cid;
    uint8_t phase;
    uint32_t sq_doorbell;
    uint32_t cq_doorbell;
};

struct nvme_namespace_info {
    uint32_t nsid;
    uint64_t capacity;
    uint8_t sector_shift;
};

static uint8_t admin_sq_storage[NVME_DATA_SIZE] __attribute__((aligned(4096)));
static uint8_t admin_cq_storage[NVME_DATA_SIZE] __attribute__((aligned(4096)));
static uint8_t io_sq_storage[NVME_DATA_SIZE] __attribute__((aligned(4096)));
static uint8_t io_cq_storage[NVME_DATA_SIZE] __attribute__((aligned(4096)));
static uint8_t data_buffer[NVME_DATA_SIZE] __attribute__((aligned(4096)));
static struct nvme_queue admin_queue;
static struct nvme_queue io_queue;
static volatile uint8_t *regs;
static uint64_t sector_count;
static uint8_t native_sector_shift;
static struct nvme_namespace_info namespaces[NVME_MAX_NAMESPACES];
static uint32_t namespace_count;
static uint32_t current_namespace;
static uint32_t doorbell_stride;
static int ready;
static int allow_reset;

static uint32_t mmio_read32(uint32_t offset) {
    return *(volatile uint32_t *)(regs + offset);
}

static void mmio_write32(uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(regs + offset) = value;
}

static void mmio_write64(uint32_t offset, uint64_t value) {
    mmio_write32(offset, (uint32_t)value);
    mmio_write32(offset + 4, (uint32_t)(value >> 32));
}

static uint64_t mmio_read64(const void *pointer) {
    const volatile uint8_t *bytes = pointer;
    uint64_t low = *(volatile uint32_t *)bytes;
    uint64_t high = *(volatile uint32_t *)(bytes + 4);
    return low | high << 32;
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

static int low_address(const void *pointer, uint64_t *address) {
    uint64_t value = (uint64_t)(uintptr_t)pointer;
    if (value == 0 || value >= NVME_LOW_MEMORY_LIMIT || address == 0) {
        return -1;
    }
    *address = value;
    return 0;
}

static void queue_setup(struct nvme_queue *queue, void *sq, void *cq, uint32_t qid) {
    memset(queue, 0, sizeof(*queue));
    queue->sq = sq;
    queue->cq = cq;
    queue->phase = 1;
    queue->sq_doorbell = NVME_DOORBELL_BASE + qid * 2 * doorbell_stride;
    queue->cq_doorbell = NVME_DOORBELL_BASE + (qid * 2 + 1) * doorbell_stride;
}

static int queue_execute(struct nvme_queue *queue, uint8_t opcode, uint32_t nsid,
                         uint32_t cdw10, uint32_t cdw11, uint32_t cdw12,
                         uint64_t prp1, uint64_t prp2) {
    uint16_t slot = queue->sq_tail & (NVME_QUEUE_ENTRIES - 1);
    volatile struct nvme_command *command = &queue->sq[slot];
    memset((void *)(uintptr_t)command, 0, sizeof(*command));
    command->opcode = opcode;
    command->cid = queue->next_cid++;
    command->nsid = nsid;
    command->cdw10 = cdw10;
    command->cdw11 = cdw11;
    command->cdw12 = cdw12;
    command->prp1 = prp1;
    command->prp2 = prp2;
    queue->sq_tail = (queue->sq_tail + 1) & (NVME_QUEUE_ENTRIES - 1);
    dma_barrier();
    mmio_write32(queue->sq_doorbell, queue->sq_tail);
    for (uint32_t attempt = 0; attempt < NVME_TIMEOUT; ++attempt) {
        volatile struct nvme_completion *completion = &queue->cq[queue->cq_head];
        uint32_t status = completion->status;
        if ((status & 1U) != queue->phase) {
            continue;
        }
        dma_barrier();
        uint32_t status_word = status & 0xFFFFU;
        queue->cq_head = (queue->cq_head + 1) & (NVME_QUEUE_ENTRIES - 1);
        mmio_write32(queue->cq_doorbell, queue->cq_head);
        if (queue->cq_head == 0) {
            queue->phase ^= 1;
        }
        return (status_word & 0xFFFEU) == 0 ? 0 : -1;
    }
    return -1;
}

static int wait_ready(int desired) {
    for (uint32_t attempt = 0; attempt < NVME_TIMEOUT; ++attempt) {
        if ((mmio_read32(NVME_CSTS) & NVME_CSTS_RDY) == (desired ? NVME_CSTS_RDY : 0)) {
            return 0;
        }
    }
    return -1;
}

static void select_namespace_info(const struct nvme_namespace_info *info) {
    current_namespace = info->nsid;
    native_sector_shift = info->sector_shift;
    uint64_t sectors_per_block = 1ULL << (info->sector_shift - 9);
    sector_count = info->capacity > 0xFFFFFFFFULL / sectors_per_block
                       ? 0xFFFFFFFFULL
                       : info->capacity * sectors_per_block;
}

static int enumerate_namespaces(void) {
    namespace_count = 0;
    current_namespace = 0;
    sector_count = 0;
    native_sector_shift = 0;
    memset(namespaces, 0, sizeof(namespaces));
    uint64_t data_address;
    if (low_address(data_buffer, &data_address) != 0) {
        return -1;
    }
    for (uint32_t nsid = 1; nsid <= NVME_MAX_NAMESPACES; ++nsid) {
        memset(data_buffer, 0, sizeof(data_buffer));
        if (queue_execute(&admin_queue, 0x06, nsid, 0, 0, 0, data_address, 0) != 0) {
            continue;
        }
        uint64_t capacity = mmio_read64(data_buffer + 8);
        uint8_t flbas = data_buffer[26] & 0x0F;
        uint8_t sector_shift = data_buffer[128 + flbas * 4 + 2] & 0xFF;
        if (capacity == 0 || (sector_shift != 9 && sector_shift != 12)) {
            continue;
        }
        namespaces[namespace_count].nsid = nsid;
        namespaces[namespace_count].capacity = capacity;
        namespaces[namespace_count].sector_shift = sector_shift;
        ++namespace_count;
    }
    if (namespace_count == 0) {
        return -1;
    }
    select_namespace_info(&namespaces[0]);
    return 0;
}

static int try_controller(uint32_t bus, uint32_t slot, uint32_t function) {
    uint32_t bar0;
    uint32_t bar1;
    uint32_t command_status;
    if (pci_read32(bus, slot, function, 0x10, &bar0) != 0 ||
        pci_read32(bus, slot, function, 0x14, &bar1) != 0 ||
        pci_read32(bus, slot, function, 0x04, &command_status) != 0) {
        return -1;
    }
    uint64_t abar = bar0 & 0xFFFFFFF0U;
    if ((bar0 & 0x04U) != 0) {
        abar |= (uint64_t)bar1 << 32;
    }
    if (abar == 0 || abar >= NVME_LOW_MEMORY_LIMIT) {
        return -1;
    }
    command_status = (command_status & 0xFFFFU) | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER;
    if (pci_write32(bus, slot, function, 0x04, command_status) != 0) {
        return -1;
    }
    regs = (volatile uint8_t *)(uintptr_t)abar;
    uint64_t cap = mmio_read64((const void *)(regs + NVME_CAP));
    if (cap == 0 || cap == 0xFFFFFFFFFFFFFFFFULL || (cap & 0xFFFFU) < NVME_QUEUE_ENTRIES - 1) {
        regs = 0;
        return -1;
    }
    uint32_t initial_cc = mmio_read32(NVME_CC);
    if ((initial_cc & NVME_CC_EN) != 0) {
        if (!allow_reset) {
            regs = 0;
            return NVME_ACTIVE_CONTROLLER;
        }
        mmio_write32(NVME_CC, 0);
        if (wait_ready(0) != 0) {
            regs = 0;
            return -1;
        }
    }
    doorbell_stride = 4U << ((cap >> 32) & 0xFU);
    memset(admin_sq_storage, 0, sizeof(admin_sq_storage));
    memset(admin_cq_storage, 0, sizeof(admin_cq_storage));
    memset(io_sq_storage, 0, sizeof(io_sq_storage));
    memset(io_cq_storage, 0, sizeof(io_cq_storage));
    memset(data_buffer, 0, sizeof(data_buffer));
    queue_setup(&admin_queue, admin_sq_storage, admin_cq_storage, 0);
    queue_setup(&io_queue, io_sq_storage, io_cq_storage, 1);
    uint64_t admin_sq_address;
    uint64_t admin_cq_address;
    if (low_address(admin_sq_storage, &admin_sq_address) != 0 ||
        low_address(admin_cq_storage, &admin_cq_address) != 0) {
        regs = 0;
        return -1;
    }
    mmio_write32(NVME_AQA, (NVME_QUEUE_ENTRIES - 1) | ((NVME_QUEUE_ENTRIES - 1) << 16));
    mmio_write64(NVME_ASQ, admin_sq_address);
    mmio_write64(NVME_ACQ, admin_cq_address);
    mmio_write32(NVME_CC, NVME_CC_EN | NVME_CC_IOSQES_64 | NVME_CC_IOCQES_16);
    if (wait_ready(1) != 0) {
        regs = 0;
        return -1;
    }
    uint64_t io_sq_address;
    uint64_t io_cq_address;
    if (low_address(io_sq_storage, &io_sq_address) != 0 ||
        low_address(io_cq_storage, &io_cq_address) != 0) {
        regs = 0;
        return -1;
    }
    if (queue_execute(&admin_queue, 0x05, 0, 1 | ((NVME_QUEUE_ENTRIES - 1) << 16),
                      1, 0, io_cq_address, 0) != 0 ||
        queue_execute(&admin_queue, 0x01, 0, 1 | ((NVME_QUEUE_ENTRIES - 1) << 16),
                      1 | (1U << 16), 0, io_sq_address, 0) != 0) {
        regs = 0;
        return -1;
    }
    if (enumerate_namespaces() != 0) {
        regs = 0;
        return -1;
    }
    return 0;
}

int nvme_init(void) {
    if (ready) {
        return 0;
    }
    ready = 0;
    sector_count = 0;
    native_sector_shift = 0;
    namespace_count = 0;
    current_namespace = 0;
    memset(namespaces, 0, sizeof(namespaces));
    regs = 0;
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
                    ((class_register >> 16) & 0xFFU) != 0x08 ||
                    ((class_register >> 8) & 0xFFU) != 0x02) {
                    continue;
                }
                int status = try_controller(bus, slot, function);
                if (status == 0) {
                    ready = 1;
                    return 0;
                }
                if (status == NVME_ACTIVE_CONTROLLER) {
                    return status;
                }
            }
        }
    }
    return -1;
}

int nvme_reset_confirm(void) {
    allow_reset = 1;
    int status = nvme_init();
    allow_reset = 0;
    return status;
}

int nvme_select_namespace(uint32_t nsid) {
    if (!ready) {
        return -1;
    }
    for (uint32_t index = 0; index < namespace_count; ++index) {
        if (namespaces[index].nsid == nsid) {
            select_namespace_info(&namespaces[index]);
            return 0;
        }
    }
    return -1;
}

uint32_t nvme_namespace_count(void) {
    return ready ? namespace_count : 0;
}

uint32_t nvme_namespace_id(uint32_t index) {
    if (!ready || index >= namespace_count) {
        return 0;
    }
    return namespaces[index].nsid;
}

uint64_t nvme_namespace_sectors(uint32_t index) {
    if (!ready || index >= namespace_count) {
        return 0;
    }
    uint64_t sectors_per_block = 1ULL << (namespaces[index].sector_shift - 9);
    uint64_t capacity = namespaces[index].capacity;
    return capacity > 0xFFFFFFFFULL / sectors_per_block
               ? 0xFFFFFFFFULL
               : capacity * sectors_per_block;
}

uint32_t nvme_namespace_sector_size(uint32_t index) {
    if (!ready || index >= namespace_count) {
        return 0;
    }
    return 1U << namespaces[index].sector_shift;
}

uint32_t nvme_current_namespace(void) {
    return ready ? current_namespace : 0;
}

int nvme_read_sector(uint32_t lba, void *buffer) {
    if (!ready || buffer == 0 || (uint64_t)lba >= sector_count) {
        return -1;
    }
    uint64_t data_address;
    if (low_address(data_buffer, &data_address) != 0) {
        return -1;
    }
    uint32_t native_lba = native_sector_shift == 9 ? lba : lba >> 3;
    size_t offset = native_sector_shift == 9 ? 0 : (lba & 7) * NVME_SECTOR_SIZE;
    if (queue_execute(&io_queue, 0x02, current_namespace, native_lba, 0, 0, data_address, 0) != 0) {
        return -1;
    }
    memcpy(buffer, data_buffer + offset, NVME_SECTOR_SIZE);
    return 0;
}

int nvme_write_sector(uint32_t lba, const void *buffer) {
    if (!ready || buffer == 0 || (uint64_t)lba >= sector_count) {
        return -1;
    }
    uint64_t data_address;
    if (low_address(data_buffer, &data_address) != 0) {
        return -1;
    }
    uint32_t native_lba = native_sector_shift == 9 ? lba : lba >> 3;
    size_t offset = native_sector_shift == 9 ? 0 : (lba & 7) * NVME_SECTOR_SIZE;
    if (native_sector_shift != 9 &&
        queue_execute(&io_queue, 0x02, current_namespace, native_lba, 0, 0, data_address, 0) != 0) {
        return -1;
    }
    memcpy(data_buffer + offset, buffer, NVME_SECTOR_SIZE);
    dma_barrier();
    return queue_execute(&io_queue, 0x01, current_namespace, native_lba, 0, NVME_WRITE_FUA, data_address, 0);
}

uint32_t nvme_sector_count(void) {
    if (sector_count > 0xFFFFFFFFULL) {
        return 0xFFFFFFFFU;
    }
    return (uint32_t)sector_count;
}
