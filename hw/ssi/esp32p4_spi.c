/*
 * ESP32-P4 SPI (SPI1, flash access path)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/ssi/esp32p4_spi.h"

static void esp32p4_spi_init(Object *obj)
{
    ESP32P4SpiState *s = ESP32P4_SPI(obj);

    /* The ROM reads in QIO with a 32-bit address phase: the 24-bit address,
     * then WB_MODE. IDF sends the same phase on revision v0.0. From v0.1 on
     * it keeps a 24-bit address, sends the mode bits in the dummy phase, and
     * sets CACHE_USR_ADDR_4BYTE for a 32-bit address. */
    s->parent.addr_phase_has_wb_mode = true;
}

static const TypeInfo esp32p4_spi_info = {
    .name = TYPE_ESP32P4_SPI,
    .parent = TYPE_ESP32C3_SPI,
    .instance_size = sizeof(ESP32P4SpiState),
    .instance_init = esp32p4_spi_init,
};

static void esp32p4_spi_register_types(void)
{
    type_register_static(&esp32p4_spi_info);
}

type_init(esp32p4_spi_register_types)
