/*
 * ESP32-S31 GPIO
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "esp32c3_gpio.h"

#define TYPE_ESP32S31_GPIO "esp32s31.gpio"
#define ESP32S31_GPIO(obj)           OBJECT_CHECK(ESP32S31GPIOState, (obj), TYPE_ESP32S31_GPIO)
#define ESP32S31_GPIO_GET_CLASS(obj) OBJECT_GET_CLASS(ESP32S31GPIOClass, obj, TYPE_ESP32S31_GPIO)
#define ESP32S31_GPIO_CLASS(klass)   OBJECT_CLASS_CHECK(ESP32S31GPIOClass, klass, TYPE_ESP32S31_GPIO)

/* Matches silicon devkit SPI_FAST_FLASH_BOOT strap reading (bit 3 set) */
#define ESP32S31_STRAP_MODE_FLASH_BOOT 0x58

typedef struct ESP32S31GPIOState {
    ESP32C3GPIOState parent;
} ESP32S31GPIOState;

typedef struct ESP32S31GPIOClass {
    ESP32C3GPIOClass parent_class;
} ESP32S31GPIOClass;
