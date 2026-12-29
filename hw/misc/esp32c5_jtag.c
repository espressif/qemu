/*
 * ESP32-C5 USB Serial JTAG emulation
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/misc/esp32c5_jtag.h"

static void esp32c5_jtag_class_init(ObjectClass *klass, void *data)
{
    ESPUsjClass *uc = ESP_USJ_CLASS(klass);

    uc->date_value = 0x02407030;
    uc->has_extended_regs = true;
    uc->has_timeout_regs = true;
}

static const TypeInfo esp32c5_jtag_info = {
    .name = TYPE_ESP32C5_JTAG,
    .parent = TYPE_ESP_USJ,
    .instance_size = sizeof(ESP32C5UsbJtagState),
    .class_init = esp32c5_jtag_class_init,
};

static void esp32c5_jtag_register_types(void)
{
    type_register_static(&esp32c5_jtag_info);
}

type_init(esp32c5_jtag_register_types)
