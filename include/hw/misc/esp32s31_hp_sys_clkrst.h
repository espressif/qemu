/*
 * ESP32-S31 HP_SYS_CLKRST
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/sysbus.h"

#define TYPE_ESP32S31_HP_SYS_CLKRST "esp32s31.hp_sys_clkrst"
#define ESP32S31_HP_SYS_CLKRST(obj) \
    OBJECT_CHECK(ESP32S31HpSysClkrstState, (obj), TYPE_ESP32S31_HP_SYS_CLKRST)

#define ESP32S31_HP_SYS_CLKRST_IO_SIZE 0x1000

/*
 * Raised while HP core1 is clocked and out of reset:
 * HPCORE1_CTRL0.CORE1_CPU_CLK_EN is set and CORE1_GLOBAL_RST_EN is clear.
 */
#define ESP32S31_HP_SYS_CLKRST_CORE1_RUN_GPIO "esp32s31.hp_sys_clkrst.core1-run"
#define ESP32S31_HP_SYS_CLKRST_CRYPTO_RST_GPIO \
    "esp32s31.hp_sys_clkrst.crypto-rst"
#define ESP32S31_HP_SYS_CLKRST_GPSPI_RST_GPIO \
    "esp32s31.hp_sys_clkrst.gpspi-rst"
#define ESP32S31_GPSPI_RST_COUNT 2

enum {
    ESP32S31_CRYPTO_RST_AES = 0,
    ESP32S31_CRYPTO_RST_SHA,
    ESP32S31_CRYPTO_RST_RSA,
    ESP32S31_CRYPTO_RST_ECC,
    ESP32S31_CRYPTO_RST_ECDSA,
    ESP32S31_CRYPTO_RST_COUNT,
};

typedef struct {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    uint32_t reg[ESP32S31_HP_SYS_CLKRST_IO_SIZE / 4];
    qemu_irq core1_run;
    qemu_irq crypto_rst[ESP32S31_CRYPTO_RST_COUNT];
    qemu_irq gpspi_rst[ESP32S31_GPSPI_RST_COUNT];
    void (*clk_changed)(void *opaque);
    void *clk_changed_opaque;
    void (*tgrt_cali_changed)(void *opaque, uint32_t cali_src, uint32_t div);
    void *tgrt_cali_opaque;
} ESP32S31HpSysClkrstState;

uint32_t esp32s31_hp_sys_clkrst_soc_clk_sel(ESP32S31HpSysClkrstState *s);
uint32_t esp32s31_hp_sys_clkrst_cpu_div(ESP32S31HpSysClkrstState *s);
