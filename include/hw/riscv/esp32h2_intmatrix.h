/*
 * ESP32-H2 Interrupt Matrix + PLIC
 *
 * The H2 splits interrupt control across two address blocks:
 *   - Interrupt mapping registers at DR_REG_INTMTX_BASE (0x60010000)
 *   - PLIC enable/priority/threshold at DR_REG_PLIC_MX_BASE (0x20001000)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/riscv/esp_plic.h"

#define ESP32H2_INT_MATRIX_INPUTS       65
#define ESP32H2_CPU_INT_COUNT           ESP_PLIC_CPU_INT_COUNT

#define ESP32H2_INT_MATRIX_OUTPUT_NAME  "misc.esp32h2.intmatrix.out_irqs"

#define TYPE_ESP32H2_INTMATRIX          "misc.esp32h2.intmatrix"
#define ESP32H2_INTMATRIX(obj) \
    OBJECT_CHECK(ESP32H2IntMatrixState, (obj), TYPE_ESP32H2_INTMATRIX)

#define ESP32H2_INTMATRIX_MAP_IO_SIZE   ESP_PLIC_DEFAULT_MAP_IO_SIZE
#define ESP32H2_PLIC_IO_SIZE            ESP_PLIC_DEFAULT_PLIC_IO_SIZE

typedef struct ESP32H2IntMatrixState {
    ESPPlicState parent_obj;
} ESP32H2IntMatrixState;
