/*
 * ESP32-S31 eFuse controller emulation
 *
 * Standalone model: ESP32-S31 has 8 RD_REPEAT_DATA words in BLOCK0 (shifting
 * BLOCK1..BLOCK9 relative to C3/P4), 10 blocks total (KEY0..KEY4), and
 * EFUSE_ECDSA_REG at 0x1D0 (shifting STATUS/CMD/INT_* by +4 bytes).
 * Offsets from IDF: components/soc/esp32s31/register/soc/efuse_reg.h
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
#include "sysemu/block-backend.h"

#define TYPE_ESP32S31_EFUSE "nvram.esp32s31.efuse"
#define ESP32S31_EFUSE(obj) \
    OBJECT_CHECK(ESP32S31EfuseState, (obj), TYPE_ESP32S31_EFUSE)

#define ESP32S31_EFUSE_IO_SIZE          0x200
#define ESP32S31_EFUSE_BLOCK_COUNT      10
/* Words 0..78 cover RD_WR_DIS (0x2C) through RD_SYS_PART2_DATA7 (0x164) */
#define ESP32S31_EFUSE_DATA_WORDS       79
#define ESP32S31_EFUSE_DATE_VALUE       0x02509194

typedef struct ESP32S31EfuseState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    BlockBackend *blk;
    qemu_irq irq;

    uint32_t pgm_data[8];
    uint32_t pgm_check[3];
    uint32_t data[ESP32S31_EFUSE_DATA_WORDS];

    uint32_t clk;
    uint32_t conf;
    uint32_t ecdsa;
    uint32_t status;
    uint32_t cmd;
    uint32_t int_raw;
    uint32_t int_ena;
    uint32_t dac_conf;
    uint32_t rd_tim_conf;
    uint32_t wr_tim_conf1;
    uint32_t wr_tim_conf2;
    uint32_t wr_tim_conf0_rs_bypass;
} ESP32S31EfuseState;
