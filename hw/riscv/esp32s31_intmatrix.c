/*
 * ESP32-S31 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "hw/riscv/esp32s31_intmatrix.h"

#define S31_INTMTX_STATUS0_OFF      0x2A8
#define S31_INTMTX_STATUS_WORDS     6
#define S31_INTMTX_DATE_OFF         0x7FC
#define S31_INTMTX_DATE_VALUE       38834448

static void esp32s31_intmatrix_class_init(ObjectClass *klass, void *data)
{
    ESPClicClass *cls = ESP_CLIC_CLASS(klass);

    cls->num_inputs = ESP32S31_INT_MATRIX_INPUTS;
    cls->output_irq_name = ESP32S31_INT_MATRIX_OUTPUT_NAME;
    cls->map_write_mask = 0x3FFu;
    cls->status_offset = S31_INTMTX_STATUS0_OFF;
    cls->status_words = S31_INTMTX_STATUS_WORDS;
    cls->date_offset = S31_INTMTX_DATE_OFF;
    cls->date_value = S31_INTMTX_DATE_VALUE;
    cls->clic_config_ro_ones = 1u; /* NVBITS=1 */
    cls->has_smode = true;
}

static const TypeInfo esp32s31_intmatrix_info = {
    .name = TYPE_ESP32S31_INTMATRIX,
    .parent = TYPE_ESP_CLIC,
    .instance_size = sizeof(ESP32S31IntMatrixState),
    .class_init = esp32s31_intmatrix_class_init,
};

static void esp32s31_intmatrix_register_types(void)
{
    type_register_static(&esp32s31_intmatrix_info);
}

type_init(esp32s31_intmatrix_register_types)
