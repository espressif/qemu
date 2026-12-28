/*
 * ESP32-S31 HP_SYSTEM and HP_ALIVE_SYS
 *
 * HP_SYSTEM (DR_REG_HP_SYS_BASE) holds CPU_INT_FROM_CPU_0..3 software IRQs,
 * CPU_CORESTALLED_ST, and ECC_MEM_LP_CTRL. HP_ALIVE_SYS
 * (DR_REG_HP_ALIVE_SYS_BASE) holds always-on HP clock enable bits.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/sysbus.h"

#define TYPE_ESP32S31_HP_SYSTEM "esp32s31.hp_system"
#define ESP32S31_HP_SYSTEM(obj) \
    OBJECT_CHECK(ESP32S31HpSystemState, (obj), TYPE_ESP32S31_HP_SYSTEM)

#define ESP32S31_HP_SYSTEM_CPU_INTR_COUNT   4
#define ESP32S31_HP_SYSTEM_IO_SIZE          0x1000
#define ESP32S31_HP_ALIVE_SYS_IO_SIZE       0x1000
#define ESP32S31_HP_SYSTEM_FROM_CPU_OFF     0x10
#define ESP32S31_HP_SYSTEM_CORESTALLED_OFF  0x64

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;
    MemoryRegion alive_iomem;
    qemu_irq irqs[ESP32S31_HP_SYSTEM_CPU_INTR_COUNT];
    uint32_t regs[ESP32S31_HP_SYSTEM_IO_SIZE / 4];
    uint32_t alive_regs[ESP32S31_HP_ALIVE_SYS_IO_SIZE / 4];
    uint32_t levels;
    /* Bit 0: core0 stalled, bit 1: core1 stalled */
    uint32_t core_stalled_mask;
} ESP32S31HpSystemState;
