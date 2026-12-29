/*
 * Shared ESP RISC-V Interrupt Matrix + CLIC base class
 *
 * Models the interrupt source-to-CPU-line mapping block (Region 0), the
 * machine-mode CLIC register block (Region 1), and an optional supervisor-mode
 * CLIC alias block (Region 2). Per-SoC subclasses configure input counts,
 * Region 0 status register offsets, and CLIC config field positions.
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

#define TYPE_ESP_CLIC "misc.esp.clic"
OBJECT_DECLARE_TYPE(ESPClicState, ESPClicClass, ESP_CLIC)

#define ESP_CLIC_MAX_INPUTS             256
#define ESP_CLIC_LEVEL_WORDS            (ESP_CLIC_MAX_INPUTS / 64)
#define ESP_CLIC_CPU_INT_COUNT          (ESP_CPU_INT_LINES_MAX)
#define ESP_CLIC_NUM_INT                48

#define ESP_CLIC_DEFAULT_MAP_IO_SIZE    0x800
#define ESP_CLIC_DEFAULT_CLIC_IO_SIZE   0x2000

/* num_trigger=4, ctlbits=3, num_int=48 (verified on C5 v1.0, P4 v3.1, S31) */
#define ESP_CLIC_INFO_DEFAULT           0x08600030u

struct ESPClicState {
    SysBusDevice parent_obj;

    MemoryRegion map_iomem;
    MemoryRegion clic_iomem;
    MemoryRegion sclic_iomem;

    /*
     * Raw Region 0 map register values; bits [5:0] hold the routed CPU line.
     * Subclasses with extra writable map bits set map_write_mask accordingly.
     */
    uint16_t irq_map[ESP_CLIC_MAX_INPUTS];

    uint8_t irq_prio[ESP_CLIC_CPU_INT_COUNT + 1];
    uint8_t irq_thres;
    uint8_t s_irq_thres;
    uint64_t irq_enabled;
    uint64_t irq_edge_pending;
    uint64_t irq_levels[ESP_CLIC_LEVEL_WORDS];

    uint32_t clic_config;
    uint32_t clic_ctrl[ESP_CLIC_NUM_INT];

    EspRISCVCPU *cpu;
    qemu_irq out_irqs[ESP_CLIC_CPU_INT_COUNT + 1];
};

struct ESPClicClass {
    SysBusDeviceClass parent_class;

    uint32_t num_inputs;
    const char *output_irq_name;
    hwaddr map_io_size;
    hwaddr clic_io_size;

    uint16_t map_write_mask;
    hwaddr status_offset;
    uint32_t status_words;
    hwaddr date_offset;
    uint32_t date_value;

    uint32_t clic_info;
    uint8_t nmbits_shift;
    uint32_t clic_config_ro_ones;
    bool has_smode;

    uint64_t (*map_read)(ESPClicState *s, hwaddr addr, unsigned int size);
    void (*map_write)(ESPClicState *s, hwaddr addr, uint64_t value,
                      unsigned int size);
};

uint32_t esp_clic_read_status_word(const ESPClicState *s, uint32_t word);
void esp_clic_map_set_source(ESPClicState *s, uint32_t idx, uint64_t value);
