/*
 * ESP32-S31 Connectivity Subsystem (CNNT_SYS_REG and CNNT_PAD_CTRL)
 *
 * Models the connectivity domain control registers (0x20359000) and dedicated
 * CNNT IO_MUX pad control registers (0x20588000) used by the ESP32-S31 EMAC
 * for reset, PHY interface selection (MII/RMII/RGMII), and PTP clock source.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/irq.h"
#include "hw/sysbus.h"

#define TYPE_ESP32S31_CNNT "esp32s31.cnnt"
OBJECT_DECLARE_SIMPLE_TYPE(ESP32S31CnntState, ESP32S31_CNNT)

#define ESP32S31_CNNT_SYS_IO_SIZE       0x100
#define ESP32S31_CNNT_PAD_IO_SIZE       0x100

#define ESP32S31_CNNT_EMAC_RST_GPIO     "esp32s31.cnnt.emac-rst"
#define ESP32S31_CNNT_SDMMC_RST_GPIO    "esp32s31.cnnt.sdmmc-rst"

typedef struct ESP32S31CnntState {
    SysBusDevice parent_obj;

    MemoryRegion sys_iomem;
    MemoryRegion pad_iomem;

    qemu_irq emac_rst;
    qemu_irq sdmmc_rst;

    uint32_t sys_regs[ESP32S31_CNNT_SYS_IO_SIZE / 4];
    uint32_t pad_regs[ESP32S31_CNNT_PAD_IO_SIZE / 4];

    void (*phy_intf_changed)(void *opaque, uint8_t phy_intf_sel);
    void *phy_intf_opaque;

    void (*ptp_clk_changed)(void *opaque, uint32_t clk_hz);
    void *ptp_clk_opaque;
} ESP32S31CnntState;
