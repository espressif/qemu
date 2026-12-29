/*
 * ESP32-C61 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "hw/riscv/esp32c61_intmatrix.h"

static void esp32c61_intmatrix_class_init(ObjectClass *klass, void *data)
{
    ESPClicClass *cls = ESP_CLIC_CLASS(klass);

    cls->num_inputs = ESP32C61_INT_MATRIX_INPUTS;
    cls->output_irq_name = ESP32C61_INT_MATRIX_OUTPUT_NAME;
    cls->status_offset = 0x108;
    cls->status_words = 3;
}

static const TypeInfo esp32c61_intmatrix_info = {
    .name = TYPE_ESP32C61_INTMATRIX,
    .parent = TYPE_ESP_CLIC,
    .instance_size = sizeof(ESP32C61IntMatrixState),
    .class_init = esp32c61_intmatrix_class_init,
};

static void esp32c61_intmatrix_register_types(void)
{
    type_register_static(&esp32c61_intmatrix_info);
}

type_init(esp32c61_intmatrix_register_types)
