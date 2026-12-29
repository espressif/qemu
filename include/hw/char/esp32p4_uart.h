/*
 * ESP32-P4 UART
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "esp32c6_uart.h"

#define TYPE_ESP32P4_UART "esp32p4_soc.uart"
#define ESP32P4_UART(obj)           OBJECT_CHECK(ESP32P4UARTState, (obj), TYPE_ESP32P4_UART)
#define ESP32P4_UART_GET_CLASS(obj) OBJECT_GET_CLASS(ESP32P4UARTClass, obj, TYPE_ESP32P4_UART)
#define ESP32P4_UART_CLASS(klass)   OBJECT_CLASS_CHECK(ESP32P4UARTClass, klass, TYPE_ESP32P4_UART)

typedef struct ESP32P4UARTState {
    ESP32C6UARTState parent;
} ESP32P4UARTState;

typedef struct ESP32P4UARTClass {
    ESP32C6UARTClass parent_class;
} ESP32P4UARTClass;
