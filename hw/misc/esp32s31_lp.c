/*
 * ESP32-S31 LP (Low Power) domain controller emulation
 *
 * Absolute MMIO is mapped at ESP32S31_LP_BASE (0x20700000, size 0x120000);
 * this device handles relative offsets within that window.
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
#include "qemu/guest-random.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/misc/esp32s31_lp.h"

/* LP_SYS (0x20700000 -> +0x0000) */
#define LP_SYS_CTRL_REG                     0x000008
#define LP_SYS_CTRL_SYS_SW_RST              (1U << 1)
#define LP_SYS_STORE0_REG                   0x00002C
#define LP_SYS_STORE15_REG                  0x000068
#define LP_SYS_BOOT_ADDR_HP_CORE1_REG       0x000164

/* LP_AONCLKRST (0x20701000 -> +0x1000) */
#define LP_AON_HPCORE0_RESET_CAUSE_OFF      0x030
#define LP_AON_HPCORE1_RESET_CAUSE_OFF      0x034
#define LP_AON_LPCORE_RESET_CAUSE_OFF       0x038
#define LP_AON_HPCORE0_RESET_CTRL_OFF       0x03C
#define LP_AON_HPCORE1_RESET_CTRL_OFF       0x040
#define LP_AON_HPCORE_SW_RESET              (1U << 20)
#define LP_AON_HP_CLK_CTRL_OFF              0x048
#define LP_AON_CPLL_DIV_OFF                 0x04C

/* PMU (0x20704000 -> +0x4000) */
#define PMU_CPU_STALL_SW_OFF                0x1EC
#define PMU_HPCORE1_STALL_CODE_S            16
#define PMU_STALL_CODE_STALLED              0x86

/* LP_I2C_ANA_MST (0x20813000 -> +0x113000) */
#define LP_I2C_ANA_MST_I2C0_CTRL_REG        0x113000
#define LP_I2C_ANA_MST_WRITE                (1U << 24)

/* TRNG (0x20814000 -> +0x114000) */
#define TRNG_CRC_DATA_REG                   0x114044
#define TRNG_CRC_SYNC_DATA_REG              0x114048

/* Non-zero reset values from IDF lp_clkrst_reg.h (verified on silicon) */
static const struct {
    hwaddr offset;
    uint32_t value;
} aonclkrst_reset[] = {
    /* XTAL frequency = 40 MHz */
    { LP_AON_HP_CLK_CTRL_OFF, 0x00000028 },
    /* CPLL ref_div=2, fb_div=15 (300 MHz out of reset) */
    { LP_AON_CPLL_DIV_OFF,    0x000000F2 },
};

/* Non-zero reset values from IDF lp_peri_clkrst_reg.h */
static const struct {
    hwaddr offset;
    uint32_t value;
} lpperi_reset[] = {
    { 0x00C, 0x40000000 },  /* RAM_CTRL: LP_RAM_CLK_EN */
    { 0x018, 0x40000000 },  /* I2CMST_CTRL: LP_I2CMST_CLK_EN */
    { 0x020, 0x40000004 },  /* ADC_CTRL: LP_ADC_CLK_EN | DIV=4 */
    { 0x024, 0x40000000 },  /* EFUSE_CTRL: LP_EFUSE_CLK_EN */
    { 0x02C, 0x40000000 },  /* TOUCH_CTRL: LP_TOUCH_CLK_EN */
    { 0x034, 0x40000000 },  /* IOMUX_CTRL: LP_IOMUX_CLK_EN */
    { 0x03C, 0x40000000 },  /* RNG_CTRL: LP_RNG_CLK_EN */
    { 0x040, 0x40000000 },  /* UART_MISC_CTRL: LP_UART_MEM_FORCE_PD */
    { 0x044, 0x80000000 },  /* CPU: LPCORE_DBGM_UNAVAILABLE */
    { 0x04C, 0x00000004 },  /* DAC_CTRL: DIV=4 */
    { 0x050, 0x80000000 },  /* DM_CTRL: LP_DM_CLK_EN */
    { 0x3FC, 38834448   },  /* DATE */
};

static void esp32s31_lp_reset_request(void *opaque, int n, int level)
{
    ESP32S31LpState *s = ESP32S31_LP(opaque);
    assert(n < ESP32S31_RESET_REASON_MAX);
    if (level) {
        s->reset_reason = n;
        qemu_irq_raise(s->cpu_reset);
    }
}

uint32_t esp32s31_lp_cpll_freq_hz(ESP32S31LpState *s, uint32_t xtal_hz)
{
    const uint32_t reg = s->aonclkrst[LP_AON_CPLL_DIV_OFF / 4];
    const uint32_t ref_div = extract32(reg, 0, 4);
    const uint32_t fb_div = extract32(reg, 4, 8);

    if (ref_div == 0 || fb_div == 0) {
        return 0;
    }
    return (uint32_t)(((uint64_t)xtal_hz * fb_div) / ref_div);
}

static void esp32s31_lp_regi2c_access(ESP32S31LpState *s, uint32_t value)
{
    const uint32_t slave = extract32(value, 0, 8);
    const uint32_t reg = extract32(value, 8, 8);
    uint32_t data = extract32(value, 16, 8);

    if (slave >= ESP32S31_REGI2C_FIRST_SLAVE &&
        slave < ESP32S31_REGI2C_FIRST_SLAVE + ESP32S31_REGI2C_SLAVES) {
        uint8_t *byte = &s->regi2c[slave - ESP32S31_REGI2C_FIRST_SLAVE][reg];

        if (value & LP_I2C_ANA_MST_WRITE) {
            *byte = data;
        } else {
            data = *byte;
        }
    }
    s->i2c0_ctrl = deposit32(value, 16, 8, data) & ~LP_I2C_ANA_MST_WRITE;
}

static uint64_t esp32s31_lp_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32S31LpState *s = ESP32S31_LP(opaque);

    if (addr >= LP_SYS_STORE0_REG && addr <= LP_SYS_STORE15_REG) {
        return s->store[(addr - LP_SYS_STORE0_REG) / 4];
    }

    if (addr == LP_SYS_BOOT_ADDR_HP_CORE1_REG) {
        return s->core1_boot_addr;
    }

    if (addr >= ESP32S31_LP_AONCLKRST_OFF &&
        addr < ESP32S31_LP_AONCLKRST_OFF + ESP32S31_LP_AONCLKRST_SIZE) {
        const hwaddr off = addr - ESP32S31_LP_AONCLKRST_OFF;
        if (off == LP_AON_HPCORE0_RESET_CAUSE_OFF ||
            off == LP_AON_HPCORE1_RESET_CAUSE_OFF ||
            off == LP_AON_LPCORE_RESET_CAUSE_OFF) {
            /* RESET_FLAG at bit 0, RESET_CAUSE at bits [6:1] */
            return (((uint32_t)s->reset_reason & 0x3f) << 1) | 1U;
        }
        return s->aonclkrst[off / 4];
    }

    if (addr >= ESP32S31_PMU_OFF &&
        addr < ESP32S31_PMU_OFF + ESP32S31_PMU_SIZE) {
        return s->pmu[(addr - ESP32S31_PMU_OFF) / 4];
    }

    if (addr >= ESP32S31_LPPERI_OFF &&
        addr < ESP32S31_LPPERI_OFF + ESP32S31_LPPERI_SIZE) {
        return s->lpperi[(addr - ESP32S31_LPPERI_OFF) / 4];
    }

    if (addr == LP_I2C_ANA_MST_I2C0_CTRL_REG) {
        return s->i2c0_ctrl;
    }

    if (addr == TRNG_CRC_DATA_REG || addr == TRNG_CRC_SYNC_DATA_REG) {
        uint32_t rng;
        qemu_guest_getrandom_nofail(&rng, sizeof(rng));
        return rng;
    }

    return 0;
}

static void esp32s31_lp_write(void *opaque, hwaddr addr, uint64_t value,
                              unsigned int size)
{
    ESP32S31LpState *s = ESP32S31_LP(opaque);

    if (addr >= LP_SYS_STORE0_REG && addr <= LP_SYS_STORE15_REG) {
        s->store[(addr - LP_SYS_STORE0_REG) / 4] = (uint32_t)value;
        return;
    }

    if (addr == LP_SYS_CTRL_REG) {
        if (value & LP_SYS_CTRL_SYS_SW_RST) {
            esp32s31_lp_reset_request(opaque, ESP32S31_CORE_SW, 1);
        }
        return;
    }

    if (addr == LP_SYS_BOOT_ADDR_HP_CORE1_REG) {
        s->core1_boot_addr = (uint32_t)value;
        return;
    }

    if (addr >= ESP32S31_LP_AONCLKRST_OFF &&
        addr < ESP32S31_LP_AONCLKRST_OFF + ESP32S31_LP_AONCLKRST_SIZE) {
        const hwaddr off = addr - ESP32S31_LP_AONCLKRST_OFF;
        if (off == LP_AON_HPCORE0_RESET_CTRL_OFF) {
            s->aonclkrst[off / 4] = (uint32_t)value & ~LP_AON_HPCORE_SW_RESET;
            if (value & LP_AON_HPCORE_SW_RESET) {
                esp32s31_lp_reset_request(opaque, ESP32S31_CPU_SW, 1);
            }
            return;
        }
        if (off == LP_AON_HPCORE1_RESET_CTRL_OFF) {
            s->aonclkrst[off / 4] = (uint32_t)value & ~LP_AON_HPCORE_SW_RESET;
            if (value & LP_AON_HPCORE_SW_RESET) {
                qemu_irq_pulse(s->core1_sw_reset);
            }
            return;
        }
        s->aonclkrst[off / 4] = (uint32_t)value;
        if (off == LP_AON_CPLL_DIV_OFF && s->clk_changed) {
            s->clk_changed(s->clk_changed_opaque);
        }
        return;
    }

    if (addr >= ESP32S31_PMU_OFF &&
        addr < ESP32S31_PMU_OFF + ESP32S31_PMU_SIZE) {
        const hwaddr off = addr - ESP32S31_PMU_OFF;
        s->pmu[off / 4] = (uint32_t)value;
        if (off == PMU_CPU_STALL_SW_OFF) {
            const uint8_t code =
                ((uint32_t)value >> PMU_HPCORE1_STALL_CODE_S) & 0xff;
            qemu_set_irq(s->core1_stall, code == PMU_STALL_CODE_STALLED);
        }
        return;
    }

    if (addr >= ESP32S31_LPPERI_OFF &&
        addr < ESP32S31_LPPERI_OFF + ESP32S31_LPPERI_SIZE) {
        s->lpperi[(addr - ESP32S31_LPPERI_OFF) / 4] = (uint32_t)value;
        return;
    }

    if (addr == LP_I2C_ANA_MST_I2C0_CTRL_REG) {
        esp32s31_lp_regi2c_access(s, value);
        return;
    }
}

static const MemoryRegionOps esp32s31_lp_ops = {
    .read = esp32s31_lp_read,
    .write = esp32s31_lp_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_lp_reset_hold(Object *obj, ResetType type)
{
    static bool first_boot = true;
    ESP32S31LpState *s = ESP32S31_LP(obj);

    if (first_boot) {
        s->reset_reason = ESP32S31_CHIP_POWER_ON;
        first_boot = false;
    }

    memset(s->aonclkrst, 0, sizeof(s->aonclkrst));
    for (size_t i = 0; i < ARRAY_SIZE(aonclkrst_reset); i++) {
        s->aonclkrst[aonclkrst_reset[i].offset / 4] = aonclkrst_reset[i].value;
    }

    memset(s->pmu, 0, sizeof(s->pmu));

    memset(s->lpperi, 0, sizeof(s->lpperi));
    for (size_t i = 0; i < ARRAY_SIZE(lpperi_reset); i++) {
        s->lpperi[lpperi_reset[i].offset / 4] = lpperi_reset[i].value;
    }

    s->core1_boot_addr = 0;
    s->i2c0_ctrl = 0;
    memset(s->regi2c, 0, sizeof(s->regi2c));

    if (s->clk_changed) {
        s->clk_changed(s->clk_changed_opaque);
    }

    qemu_irq_lower(s->cpu_reset);
    qemu_irq_lower(s->core1_stall);
}

static void esp32s31_lp_init(Object *obj)
{
    ESP32S31LpState *s = ESP32S31_LP(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s31_lp_ops, s,
                          TYPE_ESP32S31_LP, ESP32S31_LP_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    qdev_init_gpio_in(DEVICE(s), esp32s31_lp_reset_request,
                      ESP32S31_RESET_REASON_MAX);
    qdev_init_gpio_out_named(DEVICE(s), &s->cpu_reset,
                             ESP32S31_LP_RESET_GPIO, 1);
    qdev_init_gpio_out_named(DEVICE(s), &s->core1_stall,
                             ESP32S31_LP_CORE1_STALL_GPIO, 1);
    qdev_init_gpio_out_named(DEVICE(s), &s->core1_sw_reset,
                             ESP32S31_LP_CORE1_SW_RESET_GPIO, 1);

    s->reset_reason = ESP32S31_CHIP_POWER_ON;
}

static void esp32s31_lp_class_init(ObjectClass *klass, void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    rc->phases.hold = esp32s31_lp_reset_hold;
}

static const TypeInfo esp32s31_lp_info = {
    .name = TYPE_ESP32S31_LP,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31LpState),
    .instance_init = esp32s31_lp_init,
    .class_init = esp32s31_lp_class_init,
};

static void esp32s31_lp_register_types(void)
{
    type_register_static(&esp32s31_lp_info);
}

type_init(esp32s31_lp_register_types)
