/*
 * ESP32-C5 SPI_MEM (SPI0) controller
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/sysbus.h"
#include "exec/memory.h"
#include "sysemu/block-backend.h"
#include "hw/misc/ssi_psram.h"

#define TYPE_ESP32C5_SPI_MEM "esp32c5.spi_mem"
#define ESP32C5_SPI_MEM(obj) OBJECT_CHECK(ESP32C5SpiMemState, (obj), TYPE_ESP32C5_SPI_MEM)

#define TYPE_ESP32C5_MMU_REGION "esp32c5-mmu-region"

#define ESP32C5_SPI_MEM_IO_SIZE 0x400
#define ESP32C5_SPI_MEM_BASE    0x60002000

#define C5_MMU_PAGE_NUM_MASK    0x1FF
#define C5_MMU_ACCESS_SPIRAM    (1 << 9)
#define C5_MMU_VALID_BIT        (1 << 10)
#define C5_MMU_SENSITIVE_BIT    (1 << 11)
#define C5_MMU_ENTRY_COUNT      512
#define C5_MMU_PAGE_SIZE        (64 * 1024)
#define C5_MMU_MIN_PAGE_SIZE    (8 * 1024)
#define C5_EXTMEM_REGION_SIZE   ((hwaddr)C5_MMU_ENTRY_COUNT * C5_MMU_PAGE_SIZE)

#define ESP32C5_SPI_MEM_REG_COUNT (ESP32C5_SPI_MEM_IO_SIZE / sizeof(uint32_t))

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;

    IOMMUMemoryRegion iommu;
    MemoryRegion dcache;

    AddressSpace flash_as;
    MemoryRegion flash_mr;
    uint64_t flash_size;

    AddressSpace psram_as;

    uint32_t mmu_item_index;
    uint32_t mmu_entries[C5_MMU_ENTRY_COUNT];
    uint32_t mmu_power_ctrl;
    uint32_t regs[ESP32C5_SPI_MEM_REG_COUNT];

    BlockBackend *flash_blk;
    SsiPsramState *psram;
} ESP32C5SpiMemState;
