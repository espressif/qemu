/*
 * ESP32-S31 LP (Low Power) domain controller
 *
 * Covers 0x20700000..0x20820000: LP_SYS, LP_AONCLKRST, PMU, LP_PERICLKRST,
 * LP_I2C_ANA_MST, and TRNG. eFuse at 0x20715000 overlays at priority 1.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/sysbus.h"

#define TYPE_ESP32S31_LP "esp32s31.lp"
#define ESP32S31_LP(obj) OBJECT_CHECK(ESP32S31LpState, (obj), TYPE_ESP32S31_LP)

/* Covers 0x20700000..0x20820000 */
#define ESP32S31_LP_BASE                0x20700000
#define ESP32S31_LP_IO_SIZE             0x120000

#define ESP32S31_LP_RESET_GPIO          "esp32s31-lp-reset"
#define ESP32S31_LP_CORE1_STALL_GPIO    "esp32s31.lp.core1-stall"
#define ESP32S31_LP_CORE1_SW_RESET_GPIO "esp32s31.lp.core1-sw-reset"

#define ESP32S31_LP_AONCLKRST_OFF       0x001000
#define ESP32S31_LP_AONCLKRST_SIZE      0x400
#define ESP32S31_PMU_OFF                0x004000
#define ESP32S31_PMU_SIZE               0x400
#define ESP32S31_LPPERI_OFF             0x010000
#define ESP32S31_LPPERI_SIZE            0x400

/* Analog blocks on the regi2c bus use slave IDs 0x60..0x6F */
#define ESP32S31_REGI2C_FIRST_SLAVE     0x60
#define ESP32S31_REGI2C_SLAVES          16

/* Reset reasons matching IDF soc/reset_reasons.h for ESP32-S31 */
typedef enum ESP32S31ResetReason {
    ESP32S31_CHIP_POWER_ON        = 0x01,
    ESP32S31_CORE_SW              = 0x03,
    ESP32S31_CORE_DEEP_SLEEP      = 0x05,
    ESP32S31_CPU_PMU_PWR_DOWN     = 0x06,
    ESP32S31_CORE_MWDT0           = 0x07,
    ESP32S31_CORE_MWDT1           = 0x08,
    ESP32S31_CORE_RWDT            = 0x09,
    ESP32S31_CPU_MWDT             = 0x0B,
    ESP32S31_CPU_SW               = 0x0C,
    ESP32S31_CPU_RWDT             = 0x0D,
    ESP32S31_SYS_BROWN_OUT        = 0x0F,
    ESP32S31_SYS_RWDT             = 0x10,
    ESP32S31_SYS_SUPER_WDT        = 0x12,
    ESP32S31_CORE_PWR_GLITCH      = 0x13,
    ESP32S31_CORE_EFUSE_CRC       = 0x14,
    ESP32S31_CORE_USB_JTAG        = 0x16,
    ESP32S31_CORE_USB_UART        = 0x17,
    ESP32S31_CPU_JTAG             = 0x18,
    ESP32S31_CPU_LOCKUP           = 0x1A,
    ESP32S31_RESET_REASON_MAX     = 0x1B,
} ESP32S31ResetReason;

typedef struct {
    SysBusDevice parent;
    MemoryRegion iomem;

    ESP32S31ResetReason reset_reason;
    qemu_irq cpu_reset;
    qemu_irq core1_stall;
    qemu_irq core1_sw_reset;

    /* Retention registers LP_STORE0..15, kept across resets */
    uint32_t store[16];
    /* Backing arrays for LP_AONCLKRST, PMU, and LP_PERICLKRST */
    uint32_t aonclkrst[ESP32S31_LP_AONCLKRST_SIZE / 4];
    uint32_t pmu[ESP32S31_PMU_SIZE / 4];
    uint32_t lpperi[ESP32S31_LPPERI_SIZE / 4];

    uint32_t core1_boot_addr;
    uint32_t i2c0_ctrl;
    uint8_t regi2c[ESP32S31_REGI2C_SLAVES][256];

    void (*clk_changed)(void *opaque);
    void *clk_changed_opaque;
} ESP32S31LpState;

uint32_t esp32s31_lp_cpll_freq_hz(ESP32S31LpState *s, uint32_t xtal_hz);
