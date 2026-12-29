/*
 * ESP32-P4 PSRAM MSPI (SPI_MEM_S / SPI1_MEM_S) controller
 *
 * Separate from the flash SPI0 (SPI_MEM_C): different base, different MMU
 * valid-bit encoding (BIT(11) / 0x3FF page mask vs flash BIT(12) / 0x7FF).
 * Offsets from IDF: register/hw_ver3/soc/spi_mem_s_reg.h and spi1_mem_s_reg.h.
 * Window: SOC_IRAM_PSRAM_ADDRESS_LOW..HIGH = 0x48000000..0x4C000000 (64 MB).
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
#include "hw/misc/esp32p4_cache.h"

#define TYPE_ESP32P4_PSRAM_MEM "esp32p4.psram_mem"
#define ESP32P4_PSRAM_MEM(obj) \
    OBJECT_CHECK(ESP32P4PsramMemState, (obj), TYPE_ESP32P4_PSRAM_MEM)

#define TYPE_ESP32P4_PSRAM_MMU_REGION "esp32p4.psram_mmu"

#define ESP32P4_PSRAM_MEM_IO_SIZE   0x1000
#define ESP32P4_PSRAM_WINDOW_BASE   0x48000000
#define ESP32P4_PSRAM_WINDOW_SIZE   ESP32P4_FLASH_WINDOW_SIZE
/* 32 MiB AP Memory Hex-PSRAM (MR2 density=0x7, 256 Mbit) */
#define ESP32P4_PSRAM_SIZE          (32 * 1024 * 1024)
#define ESP32P4_PSRAM_MSPI0_REGS    (0x400 / 4)
#define ESP32P4_PSRAM_MSPI1_REGS    (0x200 / 4)

/* PSRAM MMU entry encoding (IDF ext_mem_defs.h) */
#define P4_PSRAM_MMU_VALID_BIT      (1U << 11)
#define P4_PSRAM_MMU_PAGE_NUM_MASK  0x3FFU
#define P4_PSRAM_MMU_MIN_PAGE_SIZE  (8 * 1024)

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;
    MemoryRegion mspi1_iomem;
    IOMMUMemoryRegion iommu;
    MemoryRegion window;
    MemoryRegion psram;
    AddressSpace psram_as;

    uint32_t mmu_item_index;
    uint32_t mmu_entries[ESP32P4_MMU_ENTRY_COUNT];
    uint32_t mmu_power_ctrl;

    uint32_t mspi0_regs[ESP32P4_PSRAM_MSPI0_REGS];
    uint32_t mspi1_regs[ESP32P4_PSRAM_MSPI1_REGS];
    uint8_t mode_regs[16];
} ESP32P4PsramMemState;
