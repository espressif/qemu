/*
 * ESP32-P4 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/riscv/esp_clic.h"
#include "hw/misc/esp32p4_reg.h"

#define ESP32P4_INT_MATRIX_OUTPUT_NAME  "misc.esp32p4.intmatrix.out_irqs"

#define TYPE_ESP32P4_INTMATRIX          "misc.esp32p4.intmatrix"
#define ESP32P4_INTMATRIX(obj) \
    OBJECT_CHECK(ESP32P4IntMatrixState, (obj), TYPE_ESP32P4_INTMATRIX)

#define ESP32P4_INT_MATRIX_MAP_IO_SIZE  ESP_CLIC_DEFAULT_MAP_IO_SIZE
#define ESP32P4_CLIC_IO_SIZE            ESP_CLIC_DEFAULT_CLIC_IO_SIZE

typedef struct ESP32P4IntMatrixState {
    ESPClicState parent_obj;
} ESP32P4IntMatrixState;
