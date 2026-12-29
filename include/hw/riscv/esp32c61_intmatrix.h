/*
 * ESP32-C61 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/riscv/esp_clic.h"

#define ESP32C61_INT_MATRIX_INPUTS      66
#define ESP32C61_CPU_INT_COUNT          ESP_CLIC_CPU_INT_COUNT
#define ESP32C61_CLIC_NUM_INT           ESP_CLIC_NUM_INT

#define ESP32C61_INT_MATRIX_OUTPUT_NAME "misc.esp32c61.intmatrix.out_irqs"

#define TYPE_ESP32C61_INTMATRIX         "misc.esp32c61.intmatrix"
#define ESP32C61_INTMATRIX(obj) \
    OBJECT_CHECK(ESP32C61IntMatrixState, (obj), TYPE_ESP32C61_INTMATRIX)

#define ESP32C61_INT_MATRIX_MAP_IO_SIZE ESP_CLIC_DEFAULT_MAP_IO_SIZE
#define ESP32C61_CLIC_IO_SIZE           ESP_CLIC_DEFAULT_CLIC_IO_SIZE

typedef struct ESP32C61IntMatrixState {
    ESPClicState parent_obj;
} ESP32C61IntMatrixState;
