/*
 * ESP32-C5 Interrupt Matrix + CLIC
 *
 * The C5 splits interrupt control across two address blocks:
 *   - Interrupt mapping registers at DR_REG_INTMTX_BASE (0x60010000)
 *   - CLIC registers at DR_REG_CLIC_BASE (0x20800000) and
 *     DR_REG_CLIC_CTRL_BASE (0x20801000)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/riscv/esp_clic.h"

#define ESP32C5_INT_MATRIX_INPUTS       84
#define ESP32C5_CPU_INT_COUNT           ESP_CLIC_CPU_INT_COUNT
#define ESP32C5_CLIC_NUM_INT            ESP_CLIC_NUM_INT

#define ESP32C5_INT_MATRIX_OUTPUT_NAME  "misc.esp32c5.intmatrix.out_irqs"

#define TYPE_ESP32C5_INTMATRIX          "misc.esp32c5.intmatrix"
#define ESP32C5_INTMATRIX(obj) \
    OBJECT_CHECK(ESP32C5IntMatrixState, (obj), TYPE_ESP32C5_INTMATRIX)

#define ESP32C5_INT_MATRIX_MAP_IO_SIZE  ESP_CLIC_DEFAULT_MAP_IO_SIZE
#define ESP32C5_CLIC_IO_SIZE            ESP_CLIC_DEFAULT_CLIC_IO_SIZE

typedef struct ESP32C5IntMatrixState {
    ESPClicState parent_obj;
} ESP32C5IntMatrixState;
