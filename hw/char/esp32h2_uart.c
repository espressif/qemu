/*
 * ESP32-H2 UART emulation
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/char/esp32h2_uart.h"

/* Autobaud pulse width in UART clock cycles: 32 MHz XTAL at 115200 baud */
#define ESP32H2_UART_AUTOBAUD_PULSE 277

static uint64_t esp32h2_uart_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32H2UARTClass *class = ESP32H2_UART_GET_CLASS(opaque);
    ESP32H2UARTState *s = ESP32H2_UART(opaque);

    switch (addr) {
    case A_ESP32C6_UART_LOWPULSE:
    case A_ESP32C6_UART_HIGHPULSE:
        return s->parent.parent.reg[R_UART_RXD_CNT] ? ESP32H2_UART_AUTOBAUD_PULSE : 0xfff;

    case A_ESP32C6_UART_DATE:
        return 0x02207250;

    case A_ESP32C6_UART_ID:
        return 0x500;

    default:
        return class->parent_uart_read(opaque, addr, size);
    }
}

static void esp32h2_uart_class_init(ObjectClass *klass, void *data)
{
    ESP32H2UARTClass *h2 = ESP32H2_UART_CLASS(klass);
    ESP32UARTClass *esp32 = ESP32_UART_CLASS(klass);

    h2->parent_uart_read = esp32->uart_read;
    esp32->uart_read = esp32h2_uart_read;
}

static const TypeInfo esp32h2_uart_info = {
    .name = TYPE_ESP32H2_UART,
    .parent = TYPE_ESP32C6_UART,
    .instance_size = sizeof(ESP32H2UARTState),
    .class_init = esp32h2_uart_class_init,
    .class_size = sizeof(ESP32H2UARTClass),
};

static void esp32h2_uart_register_types(void)
{
    type_register_static(&esp32h2_uart_info);
}

type_init(esp32h2_uart_register_types)
