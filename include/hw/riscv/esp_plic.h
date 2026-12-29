/*
 * Shared ESP RISC-V Interrupt Matrix + PLIC MX base class
 *
 * Models the interrupt source-to-CPU-line mapping block (Region 0) and the
 * machine-mode PLIC MX register block (Region 1). Per-SoC subclasses configure
 * input counts and Region 0 status register offsets.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/hw.h"
#include "hw/sysbus.h"
#include "hw/riscv/riscv_hart.h"
#include "target/riscv/esp_cpu.h"

#define TYPE_ESP_PLIC "misc.esp.plic"
OBJECT_DECLARE_TYPE(ESPPlicState, ESPPlicClass, ESP_PLIC)

#define ESP_PLIC_MAX_INPUTS             128
#define ESP_PLIC_LEVEL_WORDS            (ESP_PLIC_MAX_INPUTS / 64)
#define ESP_PLIC_CPU_INT_COUNT          (ESP_CPU_INT_LINES)

#define ESP_PLIC_DEFAULT_MAP_IO_SIZE    0x800
#define ESP_PLIC_DEFAULT_PLIC_IO_SIZE   0x400

struct ESPPlicState {
    SysBusDevice parent_obj;

    MemoryRegion map_iomem;
    MemoryRegion plic_iomem;

    uint8_t irq_map[ESP_PLIC_MAX_INPUTS];

    uint8_t irq_prio[ESP_PLIC_CPU_INT_COUNT + 1];
    uint8_t irq_thres;
    uint32_t irq_enabled;
    uint32_t irq_type;
    uint32_t irq_clear;
    uint32_t irq_edge_pending;
    uint32_t irq_edge_claimed;

    uint64_t irq_levels[ESP_PLIC_LEVEL_WORDS];

    EspRISCVCPU *cpu;
    qemu_irq out_irqs[ESP_PLIC_CPU_INT_COUNT + 1];
};

struct ESPPlicClass {
    SysBusDeviceClass parent_class;

    uint32_t num_inputs;
    const char *output_irq_name;
    hwaddr map_io_size;
    hwaddr plic_io_size;

    hwaddr status_offset;
    uint32_t status_words;
};
