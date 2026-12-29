/*
 * ESP32-C6 Interrupt Matrix + PLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "hw/riscv/esp32c6_intmatrix.h"

static void esp32c6_intmatrix_class_init(ObjectClass *klass, void *data)
{
    ESPPlicClass *cls = ESP_PLIC_CLASS(klass);

    cls->num_inputs = ESP32C6_INT_MATRIX_INPUTS;
    cls->output_irq_name = ESP32C6_INT_MATRIX_OUTPUT_NAME;
    cls->status_offset = 0x134;
    cls->status_words = 3;
}

static const TypeInfo esp32c6_intmatrix_info = {
    .name = TYPE_ESP32C6_INTMATRIX,
    .parent = TYPE_ESP_PLIC,
    .instance_size = sizeof(ESP32C6IntMatrixState),
    .class_init = esp32c6_intmatrix_class_init,
};

static void esp32c6_intmatrix_register_types(void)
{
    type_register_static(&esp32c6_intmatrix_info);
}

type_init(esp32c6_intmatrix_register_types)
