/*
 * ESP32-S31 Interrupt Matrix + CLIC
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/riscv/riscv_hart.h"
#include "target/riscv/esp_cpu.h"
#include "hw/hw.h"
#include "hw/sysbus.h"
#include "hw/misc/esp32s31_reg.h"

#define ESP32S31_INT_MATRIX_OUTPUT_NAME "misc.esp32s31.intmatrix.out_irqs"

#define TYPE_ESP32S31_INTMATRIX "misc.esp32s31.intmatrix"
#define ESP32S31_INTMATRIX(obj) \
    OBJECT_CHECK(ESP32S31IntMatrixState, (obj), TYPE_ESP32S31_INTMATRIX)

#define ESP32S31_INT_MATRIX_MAP_IO_SIZE 0x800
#define ESP32S31_CLIC_IO_SIZE           0x2000

/* 169 sources need 3x64-bit words */
#define ESP32S31_IRQ_LEVELS_WORDS       3

typedef struct ESP32S31IntMatrixState {
    SysBusDevice parent_obj;

    MemoryRegion map_iomem;
    MemoryRegion clic_iomem;
    MemoryRegion sclic_iomem;

    uint8_t irq_map[ESP32S31_INT_MATRIX_INPUTS];
    uint16_t irq_map_raw[ESP32S31_INT_MATRIX_INPUTS];

    uint8_t irq_prio[ESP32S31_CPU_INT_COUNT + 1];
    uint8_t irq_thres;
    uint8_t s_irq_thres;
    uint64_t irq_enabled;
    uint64_t irq_edge_pending;
    uint64_t irq_levels[ESP32S31_IRQ_LEVELS_WORDS];

    uint32_t clic_config;
    uint32_t clic_ctrl[ESP32S31_CLIC_NUM_INT];

    EspRISCVCPU *cpu;
    qemu_irq out_irqs[ESP32S31_CPU_INT_COUNT + 1];
} ESP32S31IntMatrixState;

_Static_assert(sizeof(uint64_t) * ESP32S31_IRQ_LEVELS_WORDS * 8 >=
               ESP32S31_INT_MATRIX_INPUTS,
               "irq_levels must cover all interrupt sources");
