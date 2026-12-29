/*
 * ESP32-C5 USB Serial JTAG emulation
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/misc/esp_usj.h"

#define TYPE_ESP32C5_JTAG "misc.esp32c5.usb_serial_jtag"
#define ESP32C5_JTAG(obj) OBJECT_CHECK(ESP32C5UsbJtagState, (obj), TYPE_ESP32C5_JTAG)

typedef struct ESP32C5UsbJtagState {
    ESPUsjState parent_object;
} ESP32C5UsbJtagState;
