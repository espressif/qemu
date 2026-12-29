/*
 * ESP32-H4 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "hw/riscv/esp32h4_intmatrix.h"

static void esp32h4_intmatrix_class_init(ObjectClass *klass, void *data)
{
    ESPClicClass *cls = ESP_CLIC_CLASS(klass);

    cls->num_inputs = ESP32H4_INT_MATRIX_INPUTS;
    cls->output_irq_name = ESP32H4_INT_MATRIX_OUTPUT_NAME;
    cls->status_offset = 0x188;
    cls->status_words = 4;
    /* CLIC_INT_CONFIG_NMBITS occupies bits [6:5] on ESP32-H4 */
    cls->nmbits_shift = 5;
}

static const TypeInfo esp32h4_intmatrix_info = {
    .name = TYPE_ESP32H4_INTMATRIX,
    .parent = TYPE_ESP_CLIC,
    .instance_size = sizeof(ESP32H4IntMatrixState),
    .class_init = esp32h4_intmatrix_class_init,
};

static void esp32h4_intmatrix_register_types(void)
{
    type_register_static(&esp32h4_intmatrix_info);
}

type_init(esp32h4_intmatrix_register_types)
