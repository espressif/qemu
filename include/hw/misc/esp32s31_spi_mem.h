/*
 * ESP32-S31 SPI_MEM (SPI0 / flash MSPI) controller
 *
 * Offsets from IDF: components/soc/esp32s31/register/soc/spi_mem_c_reg.h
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
#include "hw/misc/esp32s31_cache.h"

#define TYPE_ESP32S31_SPI_MEM "esp32s31.spi_mem"
#define ESP32S31_SPI_MEM(obj) \
    OBJECT_CHECK(ESP32S31SpiMemState, (obj), TYPE_ESP32S31_SPI_MEM)

#define ESP32S31_SPI_MEM_IO_SIZE    0x1000

/* Flash MMU entry encoding (IDF ext_mem_defs.h) */
#define S31_MMU_VALID_BIT           (1U << 12)
#define S31_MMU_PAGE_NUM_MASK       0x7FF

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;

    uint32_t mmu_item_index;
    uint32_t mmu_entries[ESP32S31_MMU_ENTRY_COUNT];
    uint32_t mmu_power_ctrl;

    BlockBackend *flash_blk;
    MemoryRegion *flash_win_mr;
} ESP32S31SpiMemState;
