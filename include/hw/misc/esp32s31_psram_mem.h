/*
 * ESP32-S31 PSRAM MSPI (SPI_MEM_S) controller
 *
 * Offsets from IDF: components/soc/esp32s31/register/soc/spi_mem_s_reg.h
 * Window: SOC_EXTRAM_LOW..HIGH = 0x50000000..0x54000000 (64 MB).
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
#include "hw/misc/esp32s31_cache.h"

#define TYPE_ESP32S31_PSRAM_MEM "esp32s31.psram_mem"
#define ESP32S31_PSRAM_MEM(obj) \
    OBJECT_CHECK(ESP32S31PsramMemState, (obj), TYPE_ESP32S31_PSRAM_MEM)

#define ESP32S31_PSRAM_MEM_IO_SIZE  0x1000
#define ESP32S31_PSRAM_WINDOW_BASE  0x50000000
#define ESP32S31_PSRAM_WINDOW_SIZE  (64 * 1024 * 1024)
#define ESP32S31_PSRAM_MSPI1_REGS   (0x200 / 4)

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;
    MemoryRegion mspi1_iomem;
    MemoryRegion psram;

    uint32_t mmu_item_index;
    uint32_t mmu_entries[ESP32S31_MMU_ENTRY_COUNT];
    uint32_t mmu_power_ctrl;

    uint32_t mspi1_regs[ESP32S31_PSRAM_MSPI1_REGS];
    uint8_t mode_regs[16];
} ESP32S31PsramMemState;
