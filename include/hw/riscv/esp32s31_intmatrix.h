/*
 * ESP32-S31 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/riscv/esp_clic.h"
#include "hw/misc/esp32s31_reg.h"

#define ESP32S31_INT_MATRIX_OUTPUT_NAME "misc.esp32s31.intmatrix.out_irqs"

#define TYPE_ESP32S31_INTMATRIX         "misc.esp32s31.intmatrix"
#define ESP32S31_INTMATRIX(obj) \
    OBJECT_CHECK(ESP32S31IntMatrixState, (obj), TYPE_ESP32S31_INTMATRIX)

#define ESP32S31_INT_MATRIX_MAP_IO_SIZE ESP_CLIC_DEFAULT_MAP_IO_SIZE
#define ESP32S31_CLIC_IO_SIZE           ESP_CLIC_DEFAULT_CLIC_IO_SIZE

typedef struct ESP32S31IntMatrixState {
    ESPClicState parent_obj;
} ESP32S31IntMatrixState;
