/*
 * ESP32-C5 UART emulation
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/char/esp32c5_uart.h"

static void esp32c5_uart_class_init(ObjectClass *klass, void *data)
{
    ESP32UARTClass *esp32 = ESP32_UART_CLASS(klass);

    esp32->sclk_freq = 48000000;
}

static const TypeInfo esp32c5_uart_info = {
    .name = TYPE_ESP32C5_UART,
    .parent = TYPE_ESP32C6_UART,
    .instance_size = sizeof(ESP32C5UARTState),
    .class_init = esp32c5_uart_class_init,
    .class_size = sizeof(ESP32C5UARTClass),
};

static void esp32c5_uart_register_types(void)
{
    type_register_static(&esp32c5_uart_info);
}

type_init(esp32c5_uart_register_types)
