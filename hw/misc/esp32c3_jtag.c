/*
 * ESP32-C3 USB Serial JTAG emulation
 *
 * Copyright (c) 2023 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/misc/esp32c3_jtag.h"

static void esp32c3_jtag_class_init(ObjectClass *klass, void *data)
{
    ESPUsjClass *uc = ESP_USJ_CLASS(klass);

    uc->date_value = 0x02007300;
}

static const TypeInfo esp32c3_jtag_info = {
    .name = TYPE_ESP32C3_JTAG,
    .parent = TYPE_ESP_USJ,
    .instance_size = sizeof(ESP32C3UsbJtagState),
    .class_init = esp32c3_jtag_class_init,
};

static void esp32c3_jtag_types(void)
{
    type_register_static(&esp32c3_jtag_info);
}

type_init(esp32c3_jtag_types)
