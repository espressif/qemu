/*
 * ESP32-P4 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "hw/riscv/esp32p4_intmatrix.h"

/*
 * Sources 0..127 map at 0x000..0x1fc, followed by INTR_STATUS_REG_0..3 at
 * 0x200..0x20c and CLOCK_GATE at 0x210. Rev >= 3.0 appends three map registers
 * at 0x214..0x21c (IDF source IDs 133..135) and INTR_STATUS_REG_4 at 0x220.
 */
#define MAP_LO_END          128
#define MAP_STATUS_START    (0x200 / sizeof(uint32_t))
#define MAP_STATUS_END      (0x210 / sizeof(uint32_t))
#define MAP_HI_START        (0x214 / sizeof(uint32_t))
#define MAP_STATUS4_REG     (0x220 / sizeof(uint32_t))

static bool esp32p4_is_map_index(uint32_t idx)
{
    return idx < MAP_LO_END ||
           (idx >= MAP_HI_START && idx < ESP32P4_INT_MATRIX_INPUTS);
}

static uint64_t esp32p4_map_read(ESPClicState *s, hwaddr addr,
                                 unsigned int size)
{
    const uint32_t idx = addr / sizeof(uint32_t);

    if (esp32p4_is_map_index(idx)) {
        return s->irq_map[idx];
    } else if (idx >= MAP_STATUS_START && idx < MAP_STATUS_END) {
        return esp_clic_read_status_word(s, idx - MAP_STATUS_START);
    } else if (idx == MAP_STATUS4_REG) {
        /* Raw source levels for rev >= 3.0 sources 133..135 in bits [2:0]. */
        const unsigned shift = MAP_HI_START - MAP_LO_END;
        return (uint32_t)((s->irq_levels[2] >> shift) & 0x7u);
    }
    return 0;
}

static void esp32p4_map_write(ESPClicState *s, hwaddr addr, uint64_t value,
                              unsigned int size)
{
    const uint32_t idx = addr / sizeof(uint32_t);

    if (esp32p4_is_map_index(idx)) {
        esp_clic_map_set_source(s, idx, value);
    }
}

static void esp32p4_intmatrix_class_init(ObjectClass *klass, void *data)
{
    ESPClicClass *cls = ESP_CLIC_CLASS(klass);

    cls->num_inputs = ESP32P4_INT_MATRIX_INPUTS;
    cls->output_irq_name = ESP32P4_INT_MATRIX_OUTPUT_NAME;
    cls->map_read = esp32p4_map_read;
    cls->map_write = esp32p4_map_write;
}

static const TypeInfo esp32p4_intmatrix_info = {
    .name = TYPE_ESP32P4_INTMATRIX,
    .parent = TYPE_ESP_CLIC,
    .instance_size = sizeof(ESP32P4IntMatrixState),
    .class_init = esp32p4_intmatrix_class_init,
};

static void esp32p4_intmatrix_register_types(void)
{
    type_register_static(&esp32p4_intmatrix_info);
}

type_init(esp32p4_intmatrix_register_types)
