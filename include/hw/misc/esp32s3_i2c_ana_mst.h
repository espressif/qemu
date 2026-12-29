/*
 * ESP32-S3 I2C Analog Master controller
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/sysbus.h"

#define TYPE_ESP32S3_I2C_ANA_MST "esp32s3.i2c_ana_mst"
#define ESP32S3_I2C_ANA_MST(obj) \
    OBJECT_CHECK(ESP32S3I2cAnaMstState, (obj), TYPE_ESP32S3_I2C_ANA_MST)

#define ESP32S3_I2C_ANA_MST_IO_SIZE 0x100
#define ESP32S3_I2C_ANA_MST_HOSTS   2
#define ESP32S3_I2C_ANA_MST_BLOCKS  256
#define ESP32S3_I2C_ANA_MST_REGS    16

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;
    uint32_t i2c_ctrl[ESP32S3_I2C_ANA_MST_HOSTS];
    uint32_t ana_conf0;
    uint32_t ana_config;
    uint32_t ana_config2;
    uint8_t regs[ESP32S3_I2C_ANA_MST_BLOCKS][ESP32S3_I2C_ANA_MST_REGS];
} ESP32S3I2cAnaMstState;
