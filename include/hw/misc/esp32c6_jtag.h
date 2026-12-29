/*
 * ESP32-C6 USB Serial JTAG emulation
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/misc/esp_usj.h"

#define TYPE_ESP32C6_JTAG "misc.esp32c6.usb_serial_jtag"
#define ESP32C6_JTAG(obj) OBJECT_CHECK(ESP32C6UsbJtagState, (obj), TYPE_ESP32C6_JTAG)

typedef struct ESP32C6UsbJtagState {
    ESPUsjState parent_object;
} ESP32C6UsbJtagState;
