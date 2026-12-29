/*
 * ESP32-S31 HP_SYS_CLKRST
 *
 * Models HP root clock selection, CPU divider, SOC_CLK_UPDATE auto-clear,
 * PLL calibration completion, TIMG0 calibration clock mux, and HP core1
 * clock/reset gating.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "qemu/bitops.h"
#include "hw/irq.h"
#include "hw/sysbus.h"
#include "hw/misc/esp32s31_hp_sys_clkrst.h"

#define S31_SOC_CLK_SEL_REG         0x000
#define S31_CPU_FREQ_CTRL0_REG      0x004
#define S31_MEM_FREQ_CTRL0_REG      0x008
#define S31_SYS_FREQ_CTRL0_REG      0x00C
#define S31_APB_FREQ_CTRL0_REG      0x010
#define S31_ROOT_CLK_CTRL0_REG      0x014
#define S31_SOC_CLK_UPDATE          (1U << 0)
#define S31_HPCORE0_CTRL0_REG       0x01C
#define S31_HPCORE1_CTRL0_REG       0x020
#define S31_CORE1_CPU_CLK_EN        (1U << 1)
#define S31_CORE1_GLOBAL_RST_EN     (1U << 2)
#define S31_CRYPTO_CTRL0_REG        0x058
#define S31_CRYPTO_AES_RST_EN       (1U << 5)
#define S31_CRYPTO_SHA_RST_EN       (1U << 7)
#define S31_CRYPTO_RSA_RST_EN       (1U << 9)
#define S31_CRYPTO_ECC_RST_EN       (1U << 13)
#define S31_CRYPTO_ECDSA_RST_EN     (1U << 17)
#define S31_GPSPI2_CTRL0_REG        0x06C
#define S31_GPSPI3_CTRL0_REG        0x070
#define S31_GPSPI_RST_EN            (1U << 2)
#define S31_TIMERGRP0_TGRT_CTRL0    0x118
#define S31_ANA_PLL_CTRL0_REG       0x174
/* PLLA, CPU, SDIO, BBPLL, MSPI, and PLL calibration done bits */
#define S31_ANA_PLL_CAL_END_ALL     0x555
#define S31_DATE_REG                0x1FC
#define S31_DATE_VALUE              0x02509110

static const struct {
    hwaddr offset;
    uint32_t value;
} hp_sys_clkrst_reset[] = {
    /* Default bus dividers (MEM=1, SYS=2, APB=1) */
    { S31_MEM_FREQ_CTRL0_REG,   0x00000001 },
    { S31_SYS_FREQ_CTRL0_REG,   0x00000002 },
    { S31_APB_FREQ_CTRL0_REG,   0x00000001 },
    /* CORE0 CLIC and CPU clocks enabled, global reset deasserted */
    { S31_HPCORE0_CTRL0_REG,    0x00000003 },
    /* CORE1 clocks disabled, global reset asserted until core0 releases it */
    { S31_HPCORE1_CTRL0_REG,    S31_CORE1_GLOBAL_RST_EN },
    /* Crypto bus clocks enabled out of reset */
    { S31_CRYPTO_CTRL0_REG,     0x00015555 },
    /* GPSPI2/GPSPI3 sys + APB clocks enabled out of reset */
    { S31_GPSPI2_CTRL0_REG,     0x00000003 },
    { S31_GPSPI3_CTRL0_REG,     0x00000003 },
    /* TIMG0 calibration clock enabled, source 8 (RC_SLOW), div 1 */
    { S31_TIMERGRP0_TGRT_CTRL0, 0x00000011 },
    { S31_DATE_REG,             S31_DATE_VALUE },
};

uint32_t esp32s31_hp_sys_clkrst_soc_clk_sel(ESP32S31HpSysClkrstState *s)
{
    return extract32(s->reg[S31_SOC_CLK_SEL_REG / 4], 0, 2);
}

uint32_t esp32s31_hp_sys_clkrst_cpu_div(ESP32S31HpSysClkrstState *s)
{
    return extract32(s->reg[S31_CPU_FREQ_CTRL0_REG / 4], 0, 8) + 1;
}

static bool esp32s31_core1_released(ESP32S31HpSysClkrstState *s)
{
    const uint32_t v = s->reg[S31_HPCORE1_CTRL0_REG / 4];
    return (v & S31_CORE1_CPU_CLK_EN) && !(v & S31_CORE1_GLOBAL_RST_EN);
}

static void esp32s31_notify_tgrt_cali(ESP32S31HpSysClkrstState *s)
{
    if (!s->tgrt_cali_changed) {
        return;
    }
    const uint32_t v = s->reg[S31_TIMERGRP0_TGRT_CTRL0 / 4];
    const uint32_t src = extract32(v, 1, 4);
    const uint32_t div = extract32(v, 5, 16) + 1;
    s->tgrt_cali_changed(s->tgrt_cali_opaque, src, div);
}

static uint64_t esp32s31_hp_sys_clkrst_read(void *opaque, hwaddr addr,
                                            unsigned int size)
{
    ESP32S31HpSysClkrstState *s = ESP32S31_HP_SYS_CLKRST(opaque);

    if (addr < ESP32S31_HP_SYS_CLKRST_IO_SIZE) {
        uint32_t val = s->reg[addr / 4];
        if (addr == S31_ANA_PLL_CTRL0_REG) {
            return val | S31_ANA_PLL_CAL_END_ALL;
        }
        return val;
    }
    return 0;
}

static void esp32s31_hp_sys_clkrst_write(void *opaque, hwaddr addr,
                                         uint64_t value, unsigned int size)
{
    ESP32S31HpSysClkrstState *s = ESP32S31_HP_SYS_CLKRST(opaque);

    if (addr >= ESP32S31_HP_SYS_CLKRST_IO_SIZE) {
        return;
    }

    const uint32_t old = s->reg[addr / 4];
    s->reg[addr / 4] = (uint32_t)value;

    if (addr == S31_ROOT_CLK_CTRL0_REG) {
        s->reg[addr / 4] &= ~S31_SOC_CLK_UPDATE;
        if (s->clk_changed) {
            s->clk_changed(s->clk_changed_opaque);
        }
    } else if (addr == S31_HPCORE1_CTRL0_REG) {
        qemu_set_irq(s->core1_run, esp32s31_core1_released(s) ? 1 : 0);
    } else if (addr == S31_CRYPTO_CTRL0_REG) {
        static const uint32_t rst_bits[ESP32S31_CRYPTO_RST_COUNT] = {
            [ESP32S31_CRYPTO_RST_AES]   = S31_CRYPTO_AES_RST_EN,
            [ESP32S31_CRYPTO_RST_SHA]   = S31_CRYPTO_SHA_RST_EN,
            [ESP32S31_CRYPTO_RST_RSA]   = S31_CRYPTO_RSA_RST_EN,
            [ESP32S31_CRYPTO_RST_ECC]   = S31_CRYPTO_ECC_RST_EN,
            [ESP32S31_CRYPTO_RST_ECDSA] = S31_CRYPTO_ECDSA_RST_EN,
        };
        const uint32_t rising = (uint32_t)value & ~old;
        for (int i = 0; i < ESP32S31_CRYPTO_RST_COUNT; i++) {
            if (rising & rst_bits[i]) {
                qemu_irq_pulse(s->crypto_rst[i]);
            }
        }
    } else if (addr == S31_GPSPI2_CTRL0_REG) {
        if (((uint32_t)value & ~old) & S31_GPSPI_RST_EN) {
            qemu_irq_pulse(s->gpspi_rst[0]);
        }
    } else if (addr == S31_GPSPI3_CTRL0_REG) {
        if (((uint32_t)value & ~old) & S31_GPSPI_RST_EN) {
            qemu_irq_pulse(s->gpspi_rst[1]);
        }
    } else if (addr == S31_TIMERGRP0_TGRT_CTRL0) {
        esp32s31_notify_tgrt_cali(s);
    }
}

static void esp32s31_hp_sys_clkrst_reset_hold(Object *obj, ResetType type)
{
    ESP32S31HpSysClkrstState *s = ESP32S31_HP_SYS_CLKRST(obj);

    memset(s->reg, 0, sizeof(s->reg));
    for (size_t i = 0; i < ARRAY_SIZE(hp_sys_clkrst_reset); i++) {
        s->reg[hp_sys_clkrst_reset[i].offset / 4] =
            hp_sys_clkrst_reset[i].value;
    }

    qemu_set_irq(s->core1_run, esp32s31_core1_released(s) ? 1 : 0);
    if (s->clk_changed) {
        s->clk_changed(s->clk_changed_opaque);
    }
    esp32s31_notify_tgrt_cali(s);
}

static const MemoryRegionOps esp32s31_hp_sys_clkrst_ops = {
    .read = esp32s31_hp_sys_clkrst_read,
    .write = esp32s31_hp_sys_clkrst_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_hp_sys_clkrst_init(Object *obj)
{
    ESP32S31HpSysClkrstState *s = ESP32S31_HP_SYS_CLKRST(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s31_hp_sys_clkrst_ops, s,
                          TYPE_ESP32S31_HP_SYS_CLKRST,
                          ESP32S31_HP_SYS_CLKRST_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    qdev_init_gpio_out_named(DEVICE(s), &s->core1_run,
                             ESP32S31_HP_SYS_CLKRST_CORE1_RUN_GPIO, 1);
    qdev_init_gpio_out_named(DEVICE(s), s->crypto_rst,
                             ESP32S31_HP_SYS_CLKRST_CRYPTO_RST_GPIO,
                             ESP32S31_CRYPTO_RST_COUNT);
    qdev_init_gpio_out_named(DEVICE(s), s->gpspi_rst,
                             ESP32S31_HP_SYS_CLKRST_GPSPI_RST_GPIO,
                             ESP32S31_GPSPI_RST_COUNT);
}

static void esp32s31_hp_sys_clkrst_class_init(ObjectClass *klass, void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    rc->phases.hold = esp32s31_hp_sys_clkrst_reset_hold;
}

static const TypeInfo esp32s31_hp_sys_clkrst_info = {
    .name = TYPE_ESP32S31_HP_SYS_CLKRST,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31HpSysClkrstState),
    .instance_init = esp32s31_hp_sys_clkrst_init,
    .class_init = esp32s31_hp_sys_clkrst_class_init,
};

static void esp32s31_hp_sys_clkrst_register_types(void)
{
    type_register_static(&esp32s31_hp_sys_clkrst_info);
}

type_init(esp32s31_hp_sys_clkrst_register_types)
