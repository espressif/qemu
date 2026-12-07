/*
 * ESP32-C61 SPI
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/ssi/esp32c61_spi.h"

static void esp32c61_spi_init(Object *obj)
{
    ESP32C61SpiState *s = ESP32C61_SPI(obj);

    /* The ROM reads in QIO with a 32-bit address phase: the 24-bit address,
     * then WB_MODE. IDF keeps a 24-bit address and sends the mode bits in the
     * phase that WB_MODE_EN adds.
     * Not confirmed on hardware: no ESP32-C61 of revision v1.0 or later was
     * available. This follows the ROM image, which programs the same
     * registers as the ROM of ESP32-C5. */
    s->parent.addr_phase_has_wb_mode = true;
}

static const TypeInfo esp32c61_spi_info = {
    .name = TYPE_ESP32C61_SPI,
    .parent = TYPE_ESP32C3_SPI,
    .instance_size = sizeof(ESP32C61SpiState),
    .instance_init = esp32c61_spi_init,
};

static void esp32c61_spi_register_types(void)
{
    type_register_static(&esp32c61_spi_info);
}

type_init(esp32c61_spi_register_types)
