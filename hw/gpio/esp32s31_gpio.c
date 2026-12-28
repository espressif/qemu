/*
 * ESP32-S31 GPIO
 *
 * Offsets from IDF: components/soc/esp32s31/register/soc/gpio_reg.h
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/gpio/esp32s31_gpio.h"

static void esp32s31_gpio_init(Object *obj)
{
    Esp32GpioState *s = ESP32_GPIO(obj);

    object_property_set_int(obj, "strap_mode", ESP32S31_STRAP_MODE_FLASH_BOOT,
                            &error_fatal);
    s->strap_offset    = 0x00;
    s->num_gpios       = 32;

    s->out_off         = 0x04;
    s->out_w1ts_off    = 0x08;
    s->out_w1tc_off    = 0x0c;
    s->enable_off      = 0x34;
    s->enable_w1ts_off = 0x38;
    s->enable_w1tc_off = 0x3c;
    s->in_off          = 0x64;
}

static const TypeInfo esp32s31_gpio_info = {
    .name = TYPE_ESP32S31_GPIO,
    .parent = TYPE_ESP32C3_GPIO,
    .instance_size = sizeof(ESP32S31GPIOState),
    .instance_init = esp32s31_gpio_init,
    .class_size = sizeof(ESP32S31GPIOClass),
};

static void esp32s31_gpio_register_types(void)
{
    type_register_static(&esp32s31_gpio_info);
}

type_init(esp32s31_gpio_register_types)
