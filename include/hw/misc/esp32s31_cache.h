/*
 * ESP32-S31 Cache controller
 *
 * Offsets from IDF: components/soc/esp32s31/register/soc/cache_reg.h
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/sysbus.h"
#include "hw/hw.h"

#define TYPE_ESP32S31_CACHE "esp32s31.cache"
#define ESP32S31_CACHE(obj) OBJECT_CHECK(ESP32S31CacheState, (obj), TYPE_ESP32S31_CACHE)

/*
 * Cached flash window: 64 MB at 0x40000000 (SOC_IROM_LOW..HIGH).
 * MMU has 1024 entries with configurable page size (32/64/128/256 KB).
 */
#define ESP32S31_FLASH_WINDOW_BASE      0x40000000
#define ESP32S31_MMU_ENTRY_COUNT        1024
#define ESP32S31_FLASH_WINDOW_SIZE      (64 * 1024 * 1024)

#define ESP32S31_CACHE_IO_SIZE          0x1000
#define ESP32S31_CACHE_REG_COUNT        (0x400 / sizeof(uint32_t))
#define ESP32S31_CACHE_REG_IDX(addr)    ((addr) / sizeof(uint32_t))

/* Register offsets from DR_REG_CACHE_BASE (0x2C000000) */
#define A_S31_CACHE_L1_FREEZE_CTRL           0x030
#define A_S31_CACHE_LOCK_CTRL                0x08C
#define A_S31_CACHE_SYNC_CTRL                0x09C
#define A_S31_CACHE_SYNC_MAP                 0x0A0
#define A_S31_CACHE_L1_ICACHE0_PRELOAD_CTRL  0x0AC
#define A_S31_CACHE_L1_ICACHE1_PRELOAD_CTRL  0x0B8
#define A_S31_CACHE_L1_ICACHE2_PRELOAD_CTRL  0x0C4
#define A_S31_CACHE_L1_ICACHE3_PRELOAD_CTRL  0x0D0
#define A_S31_CACHE_L1_DCACHE_PRELOAD_CTRL   0x0DC
#define A_S31_CACHE_L1_ICACHE0_AUTOLOAD_CTRL 0x0E8
#define A_S31_CACHE_L1_ICACHE1_AUTOLOAD_CTRL 0x0FC
#define A_S31_CACHE_L1_ICACHE2_AUTOLOAD_CTRL 0x110
#define A_S31_CACHE_L1_ICACHE3_AUTOLOAD_CTRL 0x124
#define A_S31_CACHE_L1_DCACHE_AUTOLOAD_CTRL  0x138
#define A_S31_CACHE_DATE                     0x3FC

#define S31_CACHE_DATE_VALUE            0x02503310

#define S31_CACHE_SYNC_ENA_MASK         0x0000000F
#define S31_CACHE_SYNC_DONE_BIT         (1U << 4)

#define S31_CACHE_LOCK_ENA_MASK         0x00000003
#define S31_CACHE_LOCK_DONE_BIT         (1U << 2)

#define S31_CACHE_PRELOAD_ENA_BIT       (1U << 0)
#define S31_CACHE_PRELOAD_DONE_BIT      (1U << 1)
#define S31_CACHE_AUTOLOAD_DONE_BIT     (1U << 1)

/* CACHE_L1_CACHE_FREEZE_CTRL_REG: per-cache EN at bit 4*n, DONE at 4*n+2 */
#define S31_CACHE_L1_FREEZE_UNIT_COUNT  5
#define S31_CACHE_L1_FREEZE_EN(n)       (1U << (4 * (n)))
#define S31_CACHE_L1_FREEZE_DONE(n)     (1U << (4 * (n) + 2))

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;
    MemoryRegion flash_win;
    uint32_t regs[ESP32S31_CACHE_REG_COUNT];
} ESP32S31CacheState;
